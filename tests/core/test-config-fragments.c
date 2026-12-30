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
	g_assert(config_last_error(mainconfig) == NULL);
	g_assert_cmpstr(iconfig_get_str("fragment_test", "first", NULL), ==, "two");
	g_assert_cmpstr(iconfig_get_str("fragment_test", "value", NULL), ==, "eleven_z");
	g_assert(!g_file_test(config, G_FILE_TEST_EXISTS));

	/* A regular config file takes precedence, even if it is empty. */
	g_assert(g_file_set_contents(config, "", 0, NULL));
	g_assert(settings_reread(NULL));
	g_assert(iconfig_node_traverse("fragment_test", FALSE) == NULL);
	g_assert_cmpint(g_remove(config), ==, 0);
	g_assert(settings_reread(config));
	g_assert_cmpstr(iconfig_get_str("fragment_test", "value", NULL), ==, "eleven_z");

	/* Do not replace the active configuration if the fragments fail to parse. */
	write_fragment(dir, "12_invalid", "broken = {");
	g_assert(!settings_reread(NULL));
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
	result = g_test_run();
	g_assert_cmpint(g_rmdir(home), ==, 0);
	g_free(tmp);
	return result;
}
