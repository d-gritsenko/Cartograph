#include "ui/i18n.h"

#include "ui/saves.h"
#include <stdio.h>
#include <string.h>

#define LANG_CFG_PATH "saves/.lang"

static UiLang g_lang = LANG_EN;
static Font g_font = {0};
static bool g_custom_font = false;

static void load_lang_pref(void) {
    FILE *fp = fopen(LANG_CFG_PATH, "rb");
    if (!fp) {
        g_lang = LANG_RU; /* Default to Russian for new launches */
        return;
    }
    char buf[16] = {0};
    if (fgets(buf, sizeof(buf), fp)) {
        if (strncmp(buf, "en", 2) == 0 || strncmp(buf, "EN", 2) == 0) {
            g_lang = LANG_EN;
        } else {
            g_lang = LANG_RU;
        }
    }
    fclose(fp);
}

static void save_lang_pref(void) {
    saves_ensure_dir();
    FILE *fp = fopen(LANG_CFG_PATH, "wb");
    if (!fp) {
        return;
    }
    fputs(g_lang == LANG_RU ? "ru\n" : "en\n", fp);
    fclose(fp);
}

void i18n_init(void) {
    load_lang_pref();

    const char *candidates[] = {
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        NULL
    };

    /* ASCII + Cyrillic + common punctuation */
    int codepoints[512];
    int n = 0;
    for (int cp = 0x0020; cp <= 0x007E; cp++) codepoints[n++] = cp;
    for (int cp = 0x0400; cp <= 0x04FF; cp++) codepoints[n++] = cp;
    const int extra[] = {0x00AB, 0x00BB, 0x2013, 0x2014, 0x2022, 0x2192, 0x2190, 0x00B0};
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); i++) {
        codepoints[n++] = extra[i];
    }

    for (int i = 0; candidates[i] != NULL; i++) {
        if (FileExists(candidates[i])) {
            Font f = LoadFontEx(candidates[i], 28, codepoints, n);
            if (f.texture.id > 0 && f.glyphCount > 0) {
                SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
                g_font = f;
                g_custom_font = true;
                return;
            }
        }
    }

    g_font = GetFontDefault();
    g_custom_font = false;
}

void i18n_shutdown(void) {
    if (g_custom_font) {
        UnloadFont(g_font);
        g_custom_font = false;
    }
    memset(&g_font, 0, sizeof(g_font));
}

UiLang i18n_get_lang(void) {
    return g_lang;
}

void i18n_set_lang(UiLang lang) {
    g_lang = (lang == LANG_RU) ? LANG_RU : LANG_EN;
    save_lang_pref();
}

const char *i18n_t(const char *en, const char *ru) {
    return (g_lang == LANG_RU) ? ru : en;
}

Font ui_font(void) {
    return g_font.texture.id > 0 ? g_font : GetFontDefault();
}

void ui_draw_text(const char *text, int x, int y, int font_sz, Color col) {
    if (!text || text[0] == '\0') {
        return;
    }
    Font f = ui_font();
    float spacing = g_custom_font ? 0.4f : 1.0f;
    DrawTextEx(f, text, (Vector2){(float)x, (float)y}, (float)font_sz, spacing, col);
}

int ui_measure_text(const char *text, int font_sz) {
    if (!text || text[0] == '\0') {
        return 0;
    }
    Font f = ui_font();
    float spacing = g_custom_font ? 0.4f : 1.0f;
    return (int)(MeasureTextEx(f, text, (float)font_sz, spacing).x + 0.5f);
}

typedef struct {
    const char *key;
    const char *ru;
} RuEntry;

static const char *lookup_ru(const RuEntry *table, size_t count, const char *key, const char *fallback) {
    if (g_lang != LANG_RU || !key) {
        return fallback ? fallback : key;
    }
    for (size_t i = 0; i < count; i++) {
        if (strcmp(table[i].key, key) == 0) {
            return table[i].ru;
        }
    }
    return fallback ? fallback : key;
}

static const RuEntry NATION_RU[] = {
    {"GER", "Германский Рейх"},
    {"SOV", "Советский Союз"},
    {"FRA", "Французская Республика"},
    {"ENG", "Великобритания"},
    {"ITA", "Королевство Италия"},
    {"POL", "Польская Республика"},
    {"SPA", "Испания"},
    {"POR", "Португалия"},
    {"IRE", "Ирландия"},
    {"BEL", "Бельгия"},
    {"HOL", "Нидерланды"},
    {"SWI", "Швейцария"},
    {"DEN", "Дания"},
    {"NOR", "Норвегия"},
    {"SWE", "Швеция"},
    {"FIN", "Финляндия"},
    {"BAL", "Прибалтика"},
    {"HUN", "Венгрия"},
    {"ROM", "Румыния"},
    {"YUG", "Югославия"},
    {"BUL", "Болгария"},
    {"GRE", "Греция"},
    {"TUR", "Турция"},
};

static const RuEntry PROVINCE_RU[] = {
    {"Scotland", "Шотландия"},
    {"England", "Англия"},
    {"Ireland", "Ирландия"},
    {"Portugal", "Португалия"},
    {"Northern Spain", "Сев. Испания"},
    {"Southern Spain", "Юж. Испания"},
    {"Western France", "Зап. Франция"},
    {"Ile-de-France", "Иль-де-Франс"},
    {"Alsace-Lorraine", "Эльзас-Лотарингия"},
    {"Southern France", "Юж. Франция"},
    {"Belgium", "Бельгия"},
    {"Netherlands", "Нидерланды"},
    {"Switzerland", "Швейцария"},
    {"Rhineland", "Рейнланд"},
    {"Hannover", "Ганновер"},
    {"Bavaria", "Бавария"},
    {"Brandenburg", "Бранденбург"},
    {"Silesia", "Силезия"},
    {"Bohemia", "Богемия"},
    {"Austria", "Австрия"},
    {"East Prussia", "Вост. Пруссия"},
    {"Northern Italy", "Сев. Италия"},
    {"Southern Italy", "Юж. Италия"},
    {"Sicily", "Сицилия"},
    {"Denmark", "Дания"},
    {"Norway", "Норвегия"},
    {"Sweden", "Швеция"},
    {"Southern Finland", "Юж. Финляндия"},
    {"Karelia", "Карелия"},
    {"Danzig Corridor", "Данцигский коридор"},
    {"Warsaw", "Варшава"},
    {"Krakow", "Краков"},
    {"Baltic States", "Прибалтика"},
    {"Hungary", "Венгрия"},
    {"Transylvania", "Трансильвания"},
    {"Wallachia", "Валахия"},
    {"Croatia", "Хорватия"},
    {"Serbia", "Сербия"},
    {"Bulgaria", "Болгария"},
    {"Greece", "Греция"},
    {"Turkey", "Турция"},
    {"Leningrad", "Ленинград"},
    {"Belarus", "Беларусь"},
    {"Moscow", "Москва"},
    {"Western Ukraine", "Зап. Украина"},
    {"Eastern Ukraine", "Вост. Украина"},
    {"Crimea-Don", "Крым-Дон"},
};

static const RuEntry TERRAIN_RU[] = {
    {"PLAINS", "РАВНИНЫ"},
    {"FOREST", "ЛЕСА"},
    {"HILLS", "ХОЛМЫ"},
    {"MOUNTAIN", "ГОРЫ"},
    {"URBAN", "ГОРОД"},
    {"MARSH", "БОЛОТА"},
};

static const RuEntry IDEOLOGY_RU[] = {
    {"FASCISM", "ФАШИЗМ"},
    {"COMMUNISM", "КОММУНИЗМ"},
    {"DEMOCRACY", "ДЕМОКРАТИЯ"},
    {"NON_ALIGNED", "НЕЙТРАЛИТЕТ"},
};

static const RuEntry RELATION_RU[] = {
    {"WAR", "ВОЙНА"},
    {"ALLIANCE", "АЛЬЯНС"},
    {"NEUTRAL", "НЕЙТРАЛ"},
    {"SELF", "СВОЯ"},
};

static const RuEntry TEMPLATE_RU[] = {
    {"Infantry Division", "Пехотная дивизия"},
    {"Motorized Infantry", "Мотопехота"},
    {"Panzer Division", "Танковая дивизия"},
    {"Mountain Infantry", "Горнострелки"},
    {"Garrison Brigade", "Гарнизон"},
};

static const RuEntry EVENT_TYPE_RU[] = {
    {"WAR", "ВОЙНА"},
    {"ALLIANCE", "АЛЬЯНС"},
    {"PEACE", "МИР"},
    {"CAPTURE", "ЗАХВАТ"},
    {"CAPITULATION", "КАПИТУЛЯЦИЯ"},
};

static const RuEntry NATION_SHORT_RU[] = {
    {"GER", "Германия"},
    {"SOV", "СССР"},
    {"FRA", "Франция"},
    {"ENG", "Британия"},
    {"ITA", "Италия"},
    {"POL", "Польша"},
    {"SPA", "Испания"},
    {"POR", "Португалия"},
    {"IRE", "Ирландия"},
    {"BEL", "Бельгия"},
    {"HOL", "Нидерланды"},
    {"SWI", "Швейцария"},
    {"DEN", "Дания"},
    {"NOR", "Норвегия"},
    {"SWE", "Швеция"},
    {"FIN", "Финляндия"},
    {"BAL", "Прибалтика"},
    {"HUN", "Венгрия"},
    {"ROM", "Румыния"},
    {"YUG", "Югославия"},
    {"BUL", "Болгария"},
    {"GRE", "Греция"},
    {"TUR", "Турция"},
};

const char *i18n_nation_name(const char *tag, const char *fallback) {
    return lookup_ru(NATION_RU, sizeof(NATION_RU) / sizeof(NATION_RU[0]), tag, fallback);
}

const char *i18n_nation_short(const char *tag) {
    return lookup_ru(NATION_SHORT_RU, sizeof(NATION_SHORT_RU) / sizeof(NATION_SHORT_RU[0]), tag, tag);
}

const char *i18n_unit_code(const char *tpl_name) {
    if (!tpl_name) return i18n_t("INF", "ПЕХ");
    if (strstr(tpl_name, "Panzer"))    return i18n_t("ARM", "ТНК");
    if (strstr(tpl_name, "Motorized")) return i18n_t("MOT", "МОТ");
    if (strstr(tpl_name, "Mountain"))  return i18n_t("MTN", "ГОР");
    if (strstr(tpl_name, "Garrison"))  return i18n_t("GAR", "ГАР");
    return i18n_t("INF", "ПЕХ");
}

const char *i18n_province_name(const char *name) {
    return lookup_ru(PROVINCE_RU, sizeof(PROVINCE_RU) / sizeof(PROVINCE_RU[0]), name, name);
}

const char *i18n_terrain(const char *terrain) {
    return lookup_ru(TERRAIN_RU, sizeof(TERRAIN_RU) / sizeof(TERRAIN_RU[0]), terrain, terrain);
}

const char *i18n_ideology(const char *ideology) {
    return lookup_ru(IDEOLOGY_RU, sizeof(IDEOLOGY_RU) / sizeof(IDEOLOGY_RU[0]), ideology, ideology);
}

const char *i18n_relation(const char *rel) {
    return lookup_ru(RELATION_RU, sizeof(RELATION_RU) / sizeof(RELATION_RU[0]), rel, rel);
}

const char *i18n_template_name(const char *name) {
    return lookup_ru(TEMPLATE_RU, sizeof(TEMPLATE_RU) / sizeof(TEMPLATE_RU[0]), name, name);
}

static const RuEntry REGION_RU[] = {
    {"WEST_EUROPE", "Западная Европа"},
    {"SCANDINAVIA", "Скандинавия"},
    {"BALKANS", "Балканы"},
    {"EAST_EUROPE", "Восточная Европа"},
};

static const RuEntry REGION_EN[] = {
    {"WEST_EUROPE", "Western Europe"},
    {"SCANDINAVIA", "Scandinavia"},
    {"BALKANS", "Balkans"},
    {"EAST_EUROPE", "Eastern Europe"},
};

const char *i18n_event_type(const char *type) {
    return lookup_ru(EVENT_TYPE_RU, sizeof(EVENT_TYPE_RU) / sizeof(EVENT_TYPE_RU[0]), type, type);
}

const char *i18n_region_name(const char *code) {
    if (g_lang == LANG_RU) {
        return lookup_ru(REGION_RU, sizeof(REGION_RU) / sizeof(REGION_RU[0]), code, code);
    }
    for (size_t i = 0; i < sizeof(REGION_EN) / sizeof(REGION_EN[0]); i++) {
        if (strcmp(REGION_EN[i].key, code) == 0) {
            return REGION_EN[i].ru;
        }
    }
    return code;
}
