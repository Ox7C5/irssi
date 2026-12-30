#include <irssi/src/common.h>
#include <irssi/src/core/args.h>
#include <irssi/src/core/core.h>
#include <irssi/src/core/modules.h>
#include <irssi/src/core/settings.h>
#include <irssi/src/core/signals.h>
#include <irssi/src/lib-config/iconfig.h>

#include <glib/gstdio.h>

static const char *home;

static void write_fragment(const char *dir, const char *name, const char *contents)
{
	char *path = g_build_filename(dir, name, NULL);

	g_assert(g_file_set_contents(path, contents, -1, NULL));
	g_free(path);
}

static void remove_fragment(const char *dir, const char *name)
{
	char *path = g_build_filename(dir, name, NULL);

	g_assert_cmpint(g_remove(path), ==, 0);
	g_free(path);
}

static void test_config_fragments(void)
{
	const char *config = get_irssi_config();
	char *dir = g_build_filename(home, "config.d", NULL);
	char *subdir = g_build_filename(dir, "03_directory", NULL);

	g_assert_cmpint(g_mkdir(dir, 0700), ==, 0);
	g_assert_cmpint(g_mkdir(subdir, 0700), ==, 0);
	write_fragment(dir, "11_z_end", "value = eleven_z; };");
	write_fragment(dir, "11_a_override", "value = eleven_a;\n");
	write_fragment(dir, "2_values", "first = two; value = two;\n");
	write_fragment(dir, "00_start", "fragment_test = { # no trailing newline");
	write_fragment(dir, "README", "This is not configuration.");

	modules_init();
	signals_init();
	settings_init();
	g_assert(settings_config_is_fragmented());
	g_assert(config_last_error(mainconfig) == NULL);
	g_assert_cmpstr(iconfig_get_str("fragment_test", "first", NULL), ==, "two");
	g_assert_cmpstr(iconfig_get_str("fragment_test", "value", NULL), ==, "eleven_z");
	g_assert(!g_file_test(config, G_FILE_TEST_EXISTS));

	/* A regular config file takes precedence, even if it is empty. */
	g_assert(g_file_set_contents(config, "", 0, NULL));
	g_assert(settings_reread(NULL));
	g_assert(!settings_config_is_fragmented());
	g_assert(iconfig_node_traverse("fragment_test", FALSE) == NULL);
	iconfig_set_str("aliases", "test", "echo config");
	g_assert(settings_save(NULL, FALSE));
	g_assert(settings_reread(NULL));
	g_assert_cmpstr(iconfig_get_str("aliases", "test", NULL), ==, "echo config");
	g_assert_cmpint(g_remove(config), ==, 0);
	g_assert(settings_reread(config));
	g_assert_cmpstr(iconfig_get_str("fragment_test", "value", NULL), ==, "eleven_z");

	/* Do not replace the active configuration if the fragments fail to parse. */
	write_fragment(dir, "12_invalid", "broken = {");
	g_assert(!settings_reread(NULL));
	g_assert(settings_config_is_fragmented());
	g_assert_cmpstr(iconfig_get_str("fragment_test", "value", NULL), ==, "eleven_z");
	remove_fragment(dir, "12_invalid");

	remove_fragment(dir, "00_start");
	remove_fragment(dir, "2_values");
	remove_fragment(dir, "11_a_override");
	remove_fragment(dir, "11_z_end");
	g_assert(settings_reread(NULL));
	g_assert(iconfig_node_traverse("fragment_test", FALSE) == NULL);
	settings_deinit();
	signals_deinit();
	modules_deinit();

	remove_fragment(dir, "README");
	g_assert_cmpint(g_rmdir(subdir), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
	g_free(subdir);
	g_free(dir);
}

static char *read_fragment(const char *dir, const char *name)
{
	char *path = g_build_filename(dir, name, NULL);
	char *text = NULL;

	g_assert(g_file_get_contents(path, &text, NULL, NULL));
	g_free(path);
	return text;
}

static void test_fragment_writeback(void)
{
	const char *config = get_irssi_config();
	char *dir = g_build_filename(home, "config.d", NULL);
	char *export = g_build_filename(home, "export", NULL);
	char *backup = g_strconcat(config, ".autosave", NULL);
	char *local = g_build_filename(dir, "121_local.conf", NULL);
	CONFIG_NODE *servers, *server, *menu;
	char *text;

	g_assert_cmpint(g_mkdir(dir, 0700), ==, 0);
	write_fragment(dir, "00_start",
	               "settings = { core = { duplicate = early; gone = early; split =");
	write_fragment(dir, "05_comment", "/* preserve this fragment verbatim */");
	write_fragment(dir, "11_values",
	               "  \"old\"; /* keep this comment */ }; };\n"
	               "aliases = { test_alias = \"old\"; };\n"
	               "menu = { left = { }; right = { }; };\n"
	               "servers = ( { address = one; }, { port = 6667;\n");
	write_fragment(dir, "120_end",
	               "  address = two; } );\n"
	               "settings = { core = { duplicate = late; gone = late; }; };\n");

	modules_init();
	signals_init();
	settings_init();
	g_assert(settings_config_is_fragmented());
	g_assert_cmpstr(settings_get_save_path(), ==, dir);
	settings_add_str_module("core", "test", "split", "");
	settings_set_str("split", "new\n\"value\"");
	iconfig_set_str("settings/core", "duplicate", "new");
	iconfig_set_str("settings/core", "gone", NULL);
	iconfig_set_str("settings/core", "new_key", "new");
	iconfig_set_str("aliases", "test_alias", "echo saved");
	iconfig_set_str("aliases", "001", "echo numeric");
	iconfig_set_str("new_section", "test", "local");
	iconfig_set_str("settings/new_module", "test", "local");
	menu = iconfig_node_traverse("menu", FALSE);
	iconfig_node_section_index(menu, "right", 0, NODE_TYPE_BLOCK);
	servers = iconfig_node_traverse("(servers", FALSE);
	server = config_node_nth(servers, 1);
	iconfig_node_clear(server);
	iconfig_node_set_str(server, "address", "two");
	iconfig_node_set_int(server, "port", 6697);
	iconfig_node_remove(servers, config_node_nth(servers, 0));
	server = iconfig_node_section(servers, NULL, NODE_TYPE_BLOCK);
	iconfig_node_set_str(server, "address", "three");

	/* An unusable destination must not leave other fragments half-saved. */
	g_assert_cmpint(g_mkdir(local, 0700), ==, 0);
	g_assert(!settings_save(NULL, FALSE));
	text = read_fragment(dir, "00_start");
	g_assert(strstr(text, "gone = early;") != NULL);
	g_free(text);
	g_assert_cmpint(g_rmdir(local), ==, 0);

	signal_emit("gui exit", 0);
	g_assert(!g_file_test(config, G_FILE_TEST_EXISTS));
	text = read_fragment(dir, "00_start");
	g_assert(strstr(text, "duplicate = early;") != NULL);
	g_assert(strstr(text, "gone") == NULL);
	g_free(text);
	text = read_fragment(dir, "05_comment");
	g_assert_cmpstr(text, ==, "/* preserve this fragment verbatim */");
	g_free(text);
	text = read_fragment(dir, "11_values");
	g_assert(strstr(text, "/* keep this comment */") != NULL);
	g_assert(strstr(text, "echo saved") != NULL);
	g_assert(strstr(text, "address = one") == NULL);
	g_assert(strstr(text, "6697") != NULL);
	g_free(text);
	text = read_fragment(dir, "120_end");
	g_assert(strstr(text, "three") != NULL);
	g_assert(strstr(text, "new_key") != NULL);
	g_assert(strstr(text, "new_module") == NULL);
	g_assert(strstr(text, "gone") == NULL);
	g_free(text);
	text = read_fragment(dir, "121_local.conf");
	g_assert(strstr(text, "new_section") != NULL);
	g_assert(strstr(text, "new_module") != NULL);
	g_free(text);

	/* A second write must use the adjusted spans, without reloading first. */
	settings_set_str("split", "second");
	g_assert(settings_save(NULL, FALSE));
	g_assert(settings_reread(NULL));
	g_assert_cmpstr(settings_get_str("split"), ==, "second");
	g_assert_cmpstr(iconfig_get_str("settings/core", "duplicate", NULL), ==, "new");
	g_assert_cmpstr(iconfig_get_str("settings/core", "gone", NULL), ==, NULL);
	g_assert_cmpstr(iconfig_get_str("aliases", "001", NULL), ==, "echo numeric");
	g_assert_cmpstr(config_node_nth(iconfig_node_traverse("menu", FALSE), 0)->key, ==, "right");
	servers = iconfig_node_traverse("(servers", FALSE);
	server = config_node_nth(servers, 0);
	g_assert_cmpstr(config_node_get_str(server, "address", NULL), ==, "two");
	g_assert_cmpint(config_node_get_int(server, "port", 0), ==, 6697);

	settings_set_str("split", "pending");
	g_assert(settings_save(export, FALSE));
	g_assert(settings_config_is_fragmented());
	write_fragment(dir, "05_comment", "# Changed externally\n");
	g_assert(!settings_save(NULL, FALSE));
	text = read_fragment(dir, "05_comment");
	g_assert_cmpstr(text, ==, "# Changed externally\n");
	g_free(text);
	signal_emit("gui exit", 0);
	g_assert(g_file_test(backup, G_FILE_TEST_IS_REGULAR));
	g_assert(!g_file_test(config, G_FILE_TEST_EXISTS));

	settings_deinit();
	signals_deinit();
	modules_deinit();
	g_assert_cmpint(g_remove(export), ==, 0);
	g_assert_cmpint(g_remove(backup), ==, 0);
	remove_fragment(dir, "00_start");
	remove_fragment(dir, "05_comment");
	remove_fragment(dir, "11_values");
	remove_fragment(dir, "120_end");
	remove_fragment(dir, "121_local.conf");
	g_assert_cmpint(g_rmdir(dir), ==, 0);
	g_free(backup);
	g_free(export);
	g_free(local);
	g_free(dir);
}

int main(int argc, char **argv)
{
	char *tmp, *home_arg, *options[3];
	int result;

	g_test_init(&argc, &argv, NULL);
	tmp = g_dir_make_tmp("irssi-config-fragments-XXXXXX", NULL);
	g_assert(tmp != NULL);
	home = tmp;
	home_arg = g_strdup_printf("--home=%s", home);
	options[0] = argv[0];
	options[1] = home_arg;
	options[2] = NULL;
	core_register_options();
	args_execute(2, options);
	g_free(home_arg);
	core_preinit(argv[0]);

	g_test_add_func("/settings/config-fragments", test_config_fragments);
	g_test_add_func("/settings/fragment-writeback", test_fragment_writeback);
	result = g_test_run();
	g_assert_cmpint(g_rmdir(home), ==, 0);
	g_free(tmp);
	return result;
}
