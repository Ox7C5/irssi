#include <irssi/src/common.h>
#include <irssi/src/lib-config/iconfig.h>

/* private */
int config_error(CONFIG_REC *rec, const char *msg);

typedef struct {
	gsize start, value_start, value_end, end;
} CONFIG_SPAN;

typedef void (*CONFIG_SPAN_FUNC)(CONFIG_NODE *node, CONFIG_SPAN span, gpointer data);
int config_parse_spans(CONFIG_REC *rec, const char *data, const char *name, CONFIG_SPAN_FUNC func,
                       gpointer user_data);
void config_fragments_forget(CONFIG_REC *rec, CONFIG_NODE *node);
void config_fragments_structure_changed(CONFIG_REC *rec);
void config_fragments_order_changed(CONFIG_REC *rec, CONFIG_NODE *parent);
char *config_render_node(CONFIG_NODE *node);

typedef struct _CONFIG_STAGED_FILE CONFIG_STAGED_FILE;
CONFIG_STAGED_FILE *config_stage_file(CONFIG_REC *rec, const char *fname, int mode,
                                      const char *data);
int config_commit_file(CONFIG_REC *rec, CONFIG_STAGED_FILE *file, gboolean replace);
void config_discard_file(CONFIG_STAGED_FILE *file);
