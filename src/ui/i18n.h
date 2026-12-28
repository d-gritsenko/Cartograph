#ifndef HOI_I18N_H
#define HOI_I18N_H

#include "raylib.h"
#include <stdbool.h>

typedef enum {
    LANG_EN = 0,
    LANG_RU = 1
} UiLang;

void i18n_init(void);
void i18n_shutdown(void);

UiLang i18n_get_lang(void);
void i18n_set_lang(UiLang lang);

const char *i18n_t(const char *en, const char *ru);

void i18n_set_ui_scale(float scale);
float ui_scale(void);
int ui_s(int px);

Font ui_font(void);
void ui_draw_text(const char *text, int x, int y, int font_sz, Color col);
int ui_measure_text(const char *text, int font_sz);
void ui_draw_text_world(const char *text, int x, int y, int font_sz, Color col);
int ui_measure_text_world(const char *text, int font_sz);

const char *i18n_nation_name(const char *tag, const char *fallback);
const char *i18n_nation_short(const char *tag);
const char *i18n_province_name(const char *name);
const char *i18n_terrain(const char *terrain);
const char *i18n_ideology(const char *ideology);
const char *i18n_relation(const char *rel);
const char *i18n_template_name(const char *name);
const char *i18n_event_type(const char *type);
const char *i18n_region_name(const char *code);
const char *i18n_map_mode_name(int mode);
const char *i18n_unit_code(const char *tpl_name);
void i18n_format_event_desc(const char *raw, char *out, int out_sz);

#endif
