#ifndef IRSSI_LIB_CONFIG_FRAGMENTS_H
#define IRSSI_LIB_CONFIG_FRAGMENTS_H

typedef struct _CONFIG_FRAGMENTS CONFIG_FRAGMENTS;

CONFIG_REC *config_fragments_load(const char *dirname, CONFIG_FRAGMENTS **fragments);
void config_fragments_free(CONFIG_FRAGMENTS *fragments);
void config_fragments_activate(CONFIG_FRAGMENTS *fragments, CONFIG_REC *config);
const char *config_fragments_path(CONFIG_FRAGMENTS *fragments);
gboolean config_fragments_changed(CONFIG_FRAGMENTS *fragments);
int config_fragments_save(CONFIG_FRAGMENTS *fragments, CONFIG_REC *config);

#endif
