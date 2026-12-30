test_test_config_fragments = executable(
  'test-config-fragments',
  files('test-config-fragments.c'),
  link_with : [
    libconfig_a,
    libcore_a,
  ],
  include_directories : rootinc,
  implicit_include_directories : false,
  dependencies : dep,
)
test(
  'test-config-fragments test',
  test_test_config_fragments,
  args : [
    '--tap',
  ],
  protocol : 'tap',
)
