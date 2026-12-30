#include "module.h"
#include "fragments.h"

#define LOCAL_SUFFIX "_local.conf"
#define LOCAL_FRAGMENT "99" LOCAL_SUFFIX

typedef struct {
	char *name;
	char *text;
	char *updated;
	CONFIG_STAGED_FILE *staged;
	gsize start, len;
	dev_t device;
	ino_t inode;
	mode_t mode;
} FRAGMENT;

typedef struct {
	gsize start, end;
	char *text;
} PATCH;

struct _CONFIG_FRAGMENTS {
	char *dirname;
	GPtrArray *files;
	CONFIG_REC *original;
	GHashTable *spans;
	GHashTable *links;
	GHashTable *ordered;
	CONFIG_REC *active;
};

static CONFIG_FRAGMENTS *active_fragments;

static void fragment_free(gpointer data)
{
	FRAGMENT *file = data;

	g_free(file->name);
	g_free(file->text);
	g_free(file->updated);
	config_discard_file(file->staged);
	g_free(file);
}

void config_fragments_free(CONFIG_FRAGMENTS *fragments)
{
	if (fragments == NULL)
		return;
	if (active_fragments == fragments)
		active_fragments = NULL;
	config_close(fragments->original);
	g_hash_table_destroy(fragments->spans);
	g_hash_table_destroy(fragments->links);
	g_hash_table_destroy(fragments->ordered);
	g_ptr_array_free(fragments->files, TRUE);
	g_free(fragments->dirname);
	g_free(fragments);
}

const char *config_fragments_path(CONFIG_FRAGMENTS *fragments)
{
	return fragments->dirname;
}

static gint fragment_compare(gconstpointer a, gconstpointer b)
{
	const char *left = a, *right = b;
	const char *left_digits = left + strspn(left, "0");
	const char *right_digits = right + strspn(right, "0");
	gsize left_len = strspn(left_digits, "0123456789");
	gsize right_len = strspn(right_digits, "0123456789");
	int cmp;

	/* Compare significant digits without converting potentially long prefixes. */
	if (left_len != right_len)
		return left_len < right_len ? -1 : 1;
	cmp = memcmp(left_digits, right_digits, left_len);
	return cmp != 0 ? cmp : strcmp(left, right);
}

static GPtrArray *read_fragments(const char *dirname, GError **error)
{
	GPtrArray *files = g_ptr_array_new_with_free_func(fragment_free);
	GDir *dir;
	GSList *names = NULL, *tmp;
	const char *name;

	dir = g_dir_open(dirname, 0, error);
	if (dir == NULL) {
		if (g_error_matches(*error, G_FILE_ERROR, G_FILE_ERROR_NOENT) ||
		    g_error_matches(*error, G_FILE_ERROR, G_FILE_ERROR_NOTDIR))
			g_clear_error(error);
		return files;
	}
	while ((name = g_dir_read_name(dir)) != NULL) {
		if (g_ascii_isdigit(*name))
			names = g_slist_prepend(names, g_strdup(name));
	}
	g_dir_close(dir);

	names = g_slist_sort(names, fragment_compare);
	for (tmp = names; tmp != NULL && *error == NULL; tmp = tmp->next) {
		char *path = g_build_filename(dirname, tmp->data, NULL);
		struct stat st;

		if (stat(path, &st) != 0) {
			if (errno != ENOENT && errno != ENOTDIR) {
				int err = errno;

				g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(err),
				            "%s: %s", path, g_strerror(err));
			}
		} else if (S_ISREG(st.st_mode)) {
			FRAGMENT *file = g_new0(FRAGMENT, 1);

			file->name = g_strdup(tmp->data);
			file->device = st.st_dev;
			file->inode = st.st_ino;
			file->mode = st.st_mode & 0777;
			g_ptr_array_add(files, file);
			if (g_file_get_contents(path, &file->text, &file->len, error) &&
			    memchr(file->text, '\0', file->len) != NULL)
				g_set_error(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
				            "%s contains a NUL byte", path);
		}
		g_free(path);
	}
	g_slist_free_full(names, g_free);
	return files;
}

static void record_span(CONFIG_NODE *node, CONFIG_SPAN span, gpointer data)
{
	GHashTable *spans = data;
	GArray *entries = g_hash_table_lookup(spans, node);

	if (entries == NULL) {
		entries = g_array_new(FALSE, FALSE, sizeof(CONFIG_SPAN));
		g_hash_table_insert(spans, node, entries);
	}
	g_array_append_val(entries, span);
}

static GString *join_fragments(GPtrArray *files, gboolean proposed)
{
	GString *contents = g_string_new(NULL);
	guint i;

	for (i = 0; i < files->len; i++) {
		FRAGMENT *file = g_ptr_array_index(files, i);
		const char *text = proposed && file->updated != NULL ? file->updated : file->text;

		if (!proposed)
			file->start = contents->len;
		g_string_append(contents, text);
		if (contents->len == 0 || contents->str[contents->len - 1] != '\n' || *text == '\0')
			g_string_append_c(contents, '\n');
	}
	return contents;
}

CONFIG_REC *config_fragments_load(const char *dirname, CONFIG_FRAGMENTS **result)
{
	GError *error = NULL;
	GPtrArray *files = read_fragments(dirname, &error);
	CONFIG_FRAGMENTS *fragments;
	CONFIG_REC *config;

	if (error == NULL && files->len == 0) {
		g_ptr_array_free(files, TRUE);
		return NULL;
	}
	fragments = g_new0(CONFIG_FRAGMENTS, 1);
	fragments->dirname = g_strdup(dirname);
	fragments->files = files;
	fragments->original = config_open(NULL, -1);
	fragments->spans = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                         (GDestroyNotify) g_array_unref);
	fragments->links = g_hash_table_new(g_direct_hash, g_direct_equal);
	fragments->ordered = g_hash_table_new(g_direct_hash, g_direct_equal);
	config = config_open(NULL, -1);

	if (error == NULL) {
		GString *contents = join_fragments(files, FALSE);

		config_parse_spans(fragments->original, contents->str, dirname, record_span,
		                   fragments->spans);
		config_parse_data(config, contents->str, dirname);
		g_string_free(contents, TRUE);
	} else {
		g_ptr_array_set_size(files, 0);
		config_error(fragments->original, error->message);
		config_error(config, error->message);
		g_error_free(error);
	}
	*result = fragments;
	return config;
}

/* Lists are ordered; blocks are keyed unless the caller explicitly changed their order. */
static gboolean match_nodes(CONFIG_NODE *old, CONFIG_NODE *current, GHashTable *links,
                            GHashTable *ordered)
{
	GSList *a, *b;

	if (old->type != current->type || (old->key == NULL) != (current->key == NULL) ||
	    (old->key != NULL && g_ascii_strcasecmp(old->key, current->key) != 0))
		return FALSE;
	if (!is_node_list(old)) {
		if (g_strcmp0(old->value, current->value) != 0)
			return FALSE;
	} else {
		gboolean unordered = old->type == NODE_TYPE_BLOCK &&
		                     (ordered == NULL || !g_hash_table_contains(ordered, current));

		a = config_node_first(old->value);
		b = config_node_first(current->value);
		for (; a != NULL && b != NULL; a = config_node_next(a), b = config_node_next(b)) {
			CONFIG_NODE *src = a->data;
			CONFIG_NODE *dst =
			    unordered ? config_node_find(current, src->key) : b->data;

			if (dst == NULL || !match_nodes(src, dst, links, ordered))
				return FALSE;
		}
		if (a != NULL || b != NULL)
			return FALSE;
	}
	if (links != NULL)
		g_hash_table_insert(links, current, old);
	return TRUE;
}

void config_fragments_activate(CONFIG_FRAGMENTS *fragments, CONFIG_REC *config)
{
	active_fragments = fragments;
	if (fragments != NULL) {
		fragments->active = config;
		g_hash_table_remove_all(fragments->links);
		g_hash_table_remove_all(fragments->ordered);
		match_nodes(fragments->original->mainnode, config->mainnode, fragments->links,
		            NULL);
	}
}

void config_fragments_forget(CONFIG_REC *rec, CONFIG_NODE *node)
{
	if (active_fragments != NULL && active_fragments->active == rec) {
		g_hash_table_remove(active_fragments->links, node);
		g_hash_table_remove(active_fragments->ordered, node);
	}
}

void config_fragments_structure_changed(CONFIG_REC *rec)
{
	if (active_fragments != NULL && active_fragments->active == rec)
		rec->modifycounter++;
}

void config_fragments_order_changed(CONFIG_REC *rec, CONFIG_NODE *parent)
{
	if (active_fragments != NULL && active_fragments->active == rec) {
		rec->modifycounter++;
		if (parent != rec->mainnode)
			g_hash_table_add(active_fragments->ordered, parent);
	}
}

gboolean config_fragments_changed(CONFIG_FRAGMENTS *fragments)
{
	GError *error = NULL;
	GPtrArray *files = read_fragments(fragments->dirname, &error);
	gboolean changed = error != NULL || files->len != fragments->files->len;
	guint i;

	for (i = 0; !changed && i < files->len; i++) {
		FRAGMENT *a = g_ptr_array_index(fragments->files, i);
		FRAGMENT *b = g_ptr_array_index(files, i);

		changed = strcmp(a->name, b->name) != 0 || strcmp(a->text, b->text) != 0 ||
		          a->mode != b->mode || a->device != b->device || a->inode != b->inode;
	}
	g_clear_error(&error);
	g_ptr_array_free(files, TRUE);
	return changed;
}

static void patch_free(gpointer data)
{
	PATCH *patch = data;

	g_free(patch->text);
	g_free(patch);
}

static void add_patch(GQueue *patches, gsize start, gsize end, char *text)
{
	PATCH *patch = g_new(PATCH, 1);

	*patch = (PATCH){ start, end, text };
	g_queue_push_tail(patches, patch);
}

static CONFIG_SPAN get_span(CONFIG_FRAGMENTS *fragments, CONFIG_NODE *node, gboolean last)
{
	GArray *spans = g_hash_table_lookup(fragments->spans, node);

	return g_array_index(spans, CONFIG_SPAN, last ? spans->len - 1 : 0);
}

static void remove_node(CONFIG_FRAGMENTS *fragments, GQueue *patches, CONFIG_NODE *node)
{
	GArray *spans = g_hash_table_lookup(fragments->spans, node);
	guint i;

	for (i = 0; i < spans->len; i++) {
		CONFIG_SPAN span = g_array_index(spans, CONFIG_SPAN, i);

		add_patch(patches, span.start, span.value_end, NULL);
		if (span.end > span.value_end)
			add_patch(patches, span.end - 1, span.end, NULL);
	}
}

typedef struct {
	CONFIG_FRAGMENTS *fragments;
	GQueue patches;
	GString *local;
	GPtrArray *parents;
} CONFIG_EDITS;

static void patch_node(CONFIG_EDITS *edits, CONFIG_NODE *old, CONFIG_NODE *current);

static void insert_node(GQueue *patches, CONFIG_NODE *node, gsize at, gboolean list)
{
	char *value = config_render_node(node);

	add_patch(patches, at, at, g_strconcat("\n", value, list ? ",\n" : ";\n", NULL));
	g_free(value);
}

static gboolean insert_local(CONFIG_EDITS *edits, CONFIG_NODE *node)
{
	GPtrArray *parents = edits->parents;
	CONFIG_NODE *blocks;
	GSList *children;
	char *value;
	guint i;

	/* A named block can be reopened; an anonymous list item cannot. */
	for (i = 0; i < parents->len; i++) {
		CONFIG_NODE *parent = g_ptr_array_index(parents, i);

		if (parent->type != NODE_TYPE_BLOCK || parent->key == NULL ||
		    g_hash_table_contains(edits->fragments->ordered, parent))
			return FALSE;
	}
	blocks = g_new(CONFIG_NODE, parents->len);
	children = g_new(GSList, parents->len);
	for (i = parents->len; i > 0; i--) {
		CONFIG_NODE *parent = g_ptr_array_index(parents, i - 1);

		children[i - 1] = (GSList){ node, NULL };
		blocks[i - 1] = (CONFIG_NODE){ NODE_TYPE_BLOCK, parent->key, &children[i - 1] };
		node = &blocks[i - 1];
	}
	value = config_render_node(node);
	g_string_append_printf(edits->local, "\n%s;\n", value);
	g_free(value);
	g_free(children);
	g_free(blocks);
	return TRUE;
}

static void patch_section(CONFIG_EDITS *edits, CONFIG_NODE *old, CONFIG_NODE *current)
{
	CONFIG_FRAGMENTS *fragments = edits->fragments;
	GQueue *patches = &edits->patches;
	GHashTable *indices = g_hash_table_new(g_direct_hash, g_direct_equal);
	GHashTable *retained = g_hash_table_new(g_direct_hash, g_direct_equal);
	GPtrArray *anchors = g_ptr_array_new();
	GSList *a, *b;
	CONFIG_NODE *last = NULL;
	guint i, index = 0;
	gboolean list = old->type == NODE_TYPE_LIST;
	gboolean root = old == fragments->original->mainnode;
	gboolean ordered = list || g_hash_table_contains(fragments->ordered, current);

	if (!root)
		g_ptr_array_add(edits->parents, current);

	for (a = config_node_first(old->value); a != NULL; a = config_node_next(a))
		g_hash_table_insert(indices, a->data, GUINT_TO_POINTER(++index));

	/* Keep an ordered set of original items, moving only those that cross it. */
	index = 0;
	for (b = config_node_first(current->value); b != NULL; b = config_node_next(b)) {
		CONFIG_NODE *node = b->data;
		CONFIG_NODE *src = list ? g_hash_table_lookup(fragments->links, node) :
		                          config_node_find(old, node->key);
		guint pos = GPOINTER_TO_UINT(g_hash_table_lookup(indices, src));

		if (pos == 0 || (ordered && pos <= index) || src->type != node->type)
			src = NULL;
		else {
			index = pos;
			g_hash_table_add(retained, src);
		}
		g_ptr_array_add(anchors, src);
	}

	for (a = config_node_first(old->value); a != NULL; a = config_node_next(a)) {
		if (!g_hash_table_contains(retained, a->data))
			remove_node(fragments, patches, a->data);
	}

	i = 0;
	for (b = config_node_first(current->value); b != NULL; b = config_node_next(b), i++) {
		CONFIG_NODE *src = g_ptr_array_index(anchors, i);
		CONFIG_NODE *node = b->data;
		gsize at;
		guint j;

		if (src != NULL) {
			patch_node(edits, src, node);
			last = src;
			continue;
		}
		if (root) {
			insert_local(edits, node);
			continue;
		}
		if (!ordered && is_node_list(node) && config_node_find(old, node->key) == NULL &&
		    insert_local(edits, node))
			continue;
		for (j = i + 1; ordered && j < anchors->len; j++) {
			if (g_ptr_array_index(anchors, j) != NULL)
				break;
		}
		if (ordered && j < anchors->len) {
			src = g_ptr_array_index(anchors, j);
			at = get_span(fragments, src, FALSE).start;
		} else {
			at = get_span(fragments, old, TRUE).value_end - 1;
			if (list && last != NULL) {
				CONFIG_SPAN span = get_span(fragments, last, TRUE);

				if (span.end == span.value_end)
					add_patch(patches, span.end, span.end, g_strdup(","));
				last = NULL;
			}
		}
		insert_node(patches, node, at, list);
	}

	if (!root)
		g_ptr_array_set_size(edits->parents, edits->parents->len - 1);
	g_ptr_array_free(anchors, TRUE);
	g_hash_table_destroy(retained);
	g_hash_table_destroy(indices);
}

static void patch_node(CONFIG_EDITS *edits, CONFIG_NODE *old, CONFIG_NODE *current)
{
	if (is_node_list(old))
		patch_section(edits, old, current);
	else if (g_strcmp0(old->value, current->value) != 0) {
		CONFIG_SPAN span = get_span(edits->fragments, old, TRUE);
		CONFIG_NODE value = { NODE_TYPE_VALUE, NULL, current->value };

		add_patch(&edits->patches, span.value_start, span.value_end,
		          config_render_node(&value));
	}
}

static gint patch_compare(gconstpointer a, gconstpointer b, gpointer data)
{
	const PATCH *left = a, *right = b;

	if (left->start != right->start)
		return left->start < right->start ? -1 : 1;
	return (left->end > right->end) - (left->end < right->end);
}

static char *next_local_name(const char *last)
{
	const char *digits = last + strspn(last, "0");
	char *prefix, *name;
	gsize i;

	if (fragment_compare(last, LOCAL_FRAGMENT) < 0)
		return g_strdup(LOCAL_FRAGMENT);

	/* Put new top-level entries after any block that spans input files. */
	i = strspn(digits, "0123456789");
	prefix = g_strndup(digits, i);
	while (i > 0 && prefix[i - 1] == '9')
		prefix[--i] = '0';
	if (i != 0)
		prefix[i - 1]++;
	name = g_strconcat(i == 0 ? "1" : "", prefix, LOCAL_SUFFIX, NULL);
	g_free(prefix);
	return name;
}

static void apply_patches(GPtrArray *files, GQueue *patches, const char *local)
{
	guint i;

	g_queue_sort(patches, patch_compare, NULL);
	for (i = 0; i < files->len; i++) {
		FRAGMENT *file = g_ptr_array_index(files, i);
		gsize start = file->start, stop = start + file->len, cursor = start;
		GString *text = g_string_new(NULL);
		GList *p;

		for (p = patches->head; p != NULL; p = p->next) {
			PATCH *patch = p->data;
			gsize at = MAX(start, patch->start);
			gboolean here =
			    patch->start >= start &&
			    (patch->start < stop || (patch->start == stop && file->len > 0 &&
			                             file->text[file->len - 1] != '\n'));

			if (!here && (patch->start >= stop || patch->end <= start))
				continue;
			if (at > cursor)
				g_string_append_len(text, file->text + cursor - start, at - cursor);
			if (here && patch->text != NULL)
				g_string_append(text, patch->text);
			cursor = MAX(at, MIN(stop, patch->end));
		}
		g_string_append_len(text, file->text + cursor - start, stop - cursor);
		if (strcmp(file->text, text->str) != 0)
			file->updated = g_string_free(text, FALSE);
		else
			g_string_free(text, TRUE);
	}

	if (*local != '\0') {
		FRAGMENT *local_file = g_ptr_array_index(files, files->len - 1);
		const char *suffix = local_file->name + strspn(local_file->name, "0123456789");

		if (strcmp(suffix, LOCAL_SUFFIX) != 0) {
			char *name = next_local_name(local_file->name);

			local_file = g_new0(FRAGMENT, 1);
			local_file->name = name;
			local_file->text = g_strdup("");
			local_file->mode = 0660;
			g_ptr_array_add(files, local_file);
		}
		{
			char *updated = g_strconcat(
			    local_file->updated != NULL ? local_file->updated : local_file->text,
			    local, NULL);

			g_free(local_file->updated);
			local_file->updated = updated;
		}
	}
}

static GPtrArray *copy_fragments(GPtrArray *files)
{
	GPtrArray *copy = g_ptr_array_new_with_free_func(fragment_free);
	guint i;

	for (i = 0; i < files->len; i++) {
		FRAGMENT *orig = g_ptr_array_index(files, i);
		FRAGMENT *file = g_new(FRAGMENT, 1);

		*file = *orig;
		file->name = g_strdup(orig->name);
		file->text = g_strdup(orig->text);
		g_ptr_array_add(copy, file);
	}
	return copy;
}

static int write_fragments(CONFIG_FRAGMENTS *fragments, CONFIG_REC *config, GPtrArray *files)
{
	guint i, j;
	guint original_count = fragments->files->len;

	/* Prepare every write before replacing any of the sources. */
	for (i = 0; i < files->len; i++) {
		FRAGMENT *file = g_ptr_array_index(files, i);
		char *path;
		struct stat st;

		if (file->updated == NULL)
			continue;
		for (j = 0; i < original_count && j < original_count; j++) {
			FRAGMENT *other = g_ptr_array_index(files, j);

			if (i != j && file->device == other->device && file->inode == other->inode)
				return config_error(config,
				                    "Multiple fragments refer to the same file");
		}
		path = g_build_filename(fragments->dirname, file->name, NULL);
		if (i >= original_count && (lstat(path, &st) == 0 || errno != ENOENT)) {
			char *message = g_strdup_printf("Cannot create local fragment %s", path);

			config_error(config, message);
			g_free(message);
			g_free(path);
			return -1;
		}
		file->staged = config_stage_file(config, path, file->mode, file->updated);
		g_free(path);
		if (file->staged == NULL)
			return -1;
	}
	if (config_fragments_changed(fragments))
		return config_error(config,
		                    "Configuration fragments changed on disk; reload or save "
		                    "to another file");

	for (i = 0; i < files->len; i++) {
		FRAGMENT *file = g_ptr_array_index(files, i);
		char *path;
		struct stat st;

		if (file->staged == NULL)
			continue;
		if (config_commit_file(config, file->staged, i < original_count) != 0)
			return -1;
		config_discard_file(file->staged);
		file->staged = NULL;
		g_free(file->text);
		file->text = file->updated;
		file->updated = NULL;
		file->len = strlen(file->text);
		path = g_build_filename(fragments->dirname, file->name, NULL);
		if (stat(path, &st) == 0) {
			file->device = st.st_dev;
			file->inode = st.st_ino;
			file->mode = st.st_mode & 0777;
		}
		g_free(path);
	}
	return 0;
}

int config_fragments_save(CONFIG_FRAGMENTS *fragments, CONFIG_REC *config)
{
	CONFIG_EDITS edits;
	GString *text;
	GPtrArray *files;
	GHashTable *spans;
	CONFIG_REC *proposed;

	if (config_last_error(fragments->original) != NULL)
		return config_error(config, "Cannot save fragments with configuration errors");
	if (config_fragments_changed(fragments))
		return config_error(config,
		                    "Configuration fragments changed on disk; reload or save "
		                    "to another file");

	edits = (CONFIG_EDITS){ fragments, G_QUEUE_INIT, g_string_new(NULL), g_ptr_array_new() };
	patch_section(&edits, fragments->original->mainnode, config->mainnode);
	files = copy_fragments(fragments->files);
	apply_patches(files, &edits.patches, edits.local->str);
	while (!g_queue_is_empty(&edits.patches))
		patch_free(g_queue_pop_head(&edits.patches));
	g_string_free(edits.local, TRUE);
	g_ptr_array_free(edits.parents, TRUE);

	/* Verify the exact text to be written, using the ordinary parser and merge rules. */
	spans = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                              (GDestroyNotify) g_array_unref);
	proposed = config_open(NULL, -1);
	text = join_fragments(files, TRUE);
	config_parse_spans(proposed, text->str, fragments->dirname, record_span, spans);
	g_string_free(text, TRUE);
	if (config_last_error(proposed) != NULL ||
	    !match_nodes(proposed->mainnode, config->mainnode, NULL, fragments->ordered)) {
		config_error(config, "Could not preserve the configuration by writing fragments");
		goto out;
	}

	if (write_fragments(fragments, config, files) != 0)
		goto out;
	g_ptr_array_free(fragments->files, TRUE);
	config_close(fragments->original);
	g_hash_table_destroy(fragments->spans);
	fragments->files = files;
	fragments->original = proposed;
	fragments->spans = spans;
	text = join_fragments(files, FALSE);
	g_string_free(text, TRUE);
	config_fragments_activate(fragments, config);
	g_free_and_null(config->last_error);
	return 0;

out:
	config_close(proposed);
	g_hash_table_destroy(spans);
	g_ptr_array_free(files, TRUE);
	return -1;
}
