#include "ui/i18n.h"

#include "ui/map_render.h"
#include "ui/saves.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LANG_CFG_PATH "saves/.lang"

#define FONT_CACHE_MAX 24

typedef struct {
    int pixel_size;
    Font font;
    bool loaded;
} FontCacheSlot;

static UiLang g_lang = LANG_RU;
static float g_ui_scale = 1.0f;
static char g_font_path[4096] = {0};
static int g_codepoints[768];
static int g_cp_count = 0;
static FontCacheSlot g_font_cache[FONT_CACHE_MAX];

static void load_lang_pref(void) {
    FILE *fp = fopen(LANG_CFG_PATH, "rb");
    if (!fp) {
        g_lang = LANG_RU;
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
    memset(g_font_cache, 0, sizeof(g_font_cache));
    g_font_path[0] = '\0';
    g_cp_count = 0;

    const char *candidates[] = {
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        NULL
    };

#ifdef CARTOGRAPH_ARCH
    const char *font_path = getenv("CARTOGRAPH_FONT");
    if (font_path && strlen(font_path) < sizeof(g_font_path) && FileExists(font_path)) {
        snprintf(g_font_path, sizeof(g_font_path), "%s", font_path);
    }
#endif

    for (int i = 0; g_font_path[0] == '\0' && candidates[i] != NULL; i++) {
        if (FileExists(candidates[i])) {
            snprintf(g_font_path, sizeof(g_font_path), "%s", candidates[i]);
            break;
        }
    }

    for (int cp = 0x0020; cp <= 0x007E; cp++) g_codepoints[g_cp_count++] = cp;
    for (int cp = 0x00C0; cp <= 0x017F; cp++) g_codepoints[g_cp_count++] = cp;
    for (int cp = 0x0400; cp <= 0x04FF; cp++) g_codepoints[g_cp_count++] = cp;
    const int extra[] = {0x00AB, 0x00BB, 0x2013, 0x2014, 0x2022, 0x2192, 0x2190, 0x00B0};
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); i++) {
        g_codepoints[g_cp_count++] = extra[i];
    }
}

void i18n_shutdown(void) {
    for (int s = 0; s < FONT_CACHE_MAX; s++) {
        if (g_font_cache[s].loaded) {
            UnloadFont(g_font_cache[s].font);
            g_font_cache[s].loaded = false;
        }
    }
    memset(g_font_cache, 0, sizeof(g_font_cache));
}

void i18n_set_ui_scale(float scale) {
    if (scale < 0.85f) scale = 0.85f;
    if (scale > 1.75f) scale = 1.75f;
    g_ui_scale = scale;
}

float ui_scale(void) {
    return g_ui_scale;
}

int ui_s(int px) {
    return (int)((float)px * g_ui_scale + (px >= 0 ? 0.5f : -0.5f));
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

static Font *get_cached_font(int pixel_sz) {
    if (g_font_path[0] == '\0') {
        return NULL;
    }
    if (pixel_sz < 10) pixel_sz = 10;
    if (pixel_sz > 64) pixel_sz = 64;

    int free_idx = -1;
    int best_idx = -1;
    int best_diff = 9999;

    for (int s = 0; s < FONT_CACHE_MAX; s++) {
        if (g_font_cache[s].loaded) {
            if (g_font_cache[s].pixel_size == pixel_sz) {
                return &g_font_cache[s].font;
            }
            int diff = g_font_cache[s].pixel_size - pixel_sz;
            if (diff < 0) diff = -diff;
            if (diff < best_diff) {
                best_diff = diff;
                best_idx = s;
            }
        } else if (free_idx < 0) {
            free_idx = s;
        }
    }

    if (free_idx >= 0) {
        Font f = LoadFontEx(g_font_path, pixel_sz, g_codepoints, g_cp_count);
        if (f.texture.id > 0 && f.glyphCount > 0) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_POINT);
            g_font_cache[free_idx].pixel_size = pixel_sz;
            g_font_cache[free_idx].font = f;
            g_font_cache[free_idx].loaded = true;
            return &g_font_cache[free_idx].font;
        }
    }

    return best_idx >= 0 ? &g_font_cache[best_idx].font : NULL;
}

Font ui_font(void) {
    Font *f = get_cached_font(ui_s(13));
    return f ? *f : GetFontDefault();
}

void ui_draw_text_world(const char *text, int x, int y, int font_sz, Color col) {
    if (!text || text[0] == '\0') return;
    int px = font_sz < 11 ? 11 : font_sz;
    Font *f = get_cached_font(px);
    if (f) {
        DrawTextEx(*f, text, (Vector2){(float)x, (float)y}, (float)px, 0.0f, col);
    } else {
        DrawText(text, x, y, px, col);
    }
}

int ui_measure_text_world(const char *text, int font_sz) {
    if (!text || text[0] == '\0') return 0;
    int px = font_sz < 11 ? 11 : font_sz;
    Font *f = get_cached_font(px);
    if (f) {
        return (int)(MeasureTextEx(*f, text, (float)px, 0.0f).x + 0.5f);
    }
    return MeasureText(text, px);
}

void ui_draw_text(const char *text, int x, int y, int font_sz, Color col) {
    if (!text || text[0] == '\0') return;
    int px = ui_s(font_sz < 11 ? 11 : font_sz);
    Font *f = get_cached_font(px);
    if (f) {
        DrawTextEx(*f, text, (Vector2){(float)x, (float)y}, (float)px, 0.0f, col);
    } else {
        DrawText(text, x, y, px, col);
    }
}

int ui_measure_text(const char *text, int font_sz) {
    if (!text || text[0] == '\0') return 0;
    int px = ui_s(font_sz < 11 ? 11 : font_sz);
    Font *f = get_cached_font(px);
    if (f) {
        return (int)(MeasureTextEx(*f, text, (float)px, 0.0f).x + 0.5f);
    }
    return MeasureText(text, px);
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
    {"IRQ", "Королевство Ирак"},
    {"PER", "Иран"},
    {"SAU", "Саудовская Аравия"},
    {"AFG", "Афганистан"},
};

static const RuEntry NATION_FULLNAME_RU[] = {
    {"German Reich", "Германский Рейх"},
    {"Soviet Union", "Советский Союз"},
    {"French Republic", "Французская Республика"},
    {"United Kingdom", "Великобритания"},
    {"Kingdom of Italy", "Королевство Италия"},
    {"Second Polish Rep.", "Польская Республика"},
    {"Spanish State", "Испания"},
    {"Portugal", "Португалия"},
    {"Ireland", "Ирландия"},
    {"Belgium", "Бельгия"},
    {"Netherlands", "Нидерланды"},
    {"Switzerland", "Швейцария"},
    {"Denmark", "Дания"},
    {"Norway", "Норвегия"},
    {"Sweden", "Швеция"},
    {"Finland", "Финляндия"},
    {"Baltic States", "Прибалтика"},
    {"Kingdom of Hungary", "Венгрия"},
    {"Kingdom of Romania", "Румыния"},
    {"Yugoslavia", "Югославия"},
    {"Bulgaria", "Болгария"},
    {"Greece", "Греция"},
    {"Turkey", "Турция"},
    {"Kingdom of Iraq", "Королевство Ирак"},
    {"Imperial State of Iran", "Иран"},
    {"Saudi Arabia", "Саудовская Аравия"},
    {"Afghanistan", "Афганистан"},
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
    {"IRQ", "Ирак"},
    {"PER", "Иран"},
    {"SAU", "Сауд. Аравия"},
    {"AFG", "Афганистан"},
};

static const RuEntry PROVINCE_RU[] = {
    {"Scotland", "Шотландия"},
    {"England", "Англия"},
    {"Southern England", "Юж. Англия"},
    {"Northern England", "Сев. Англия"},
    {"Ireland", "Ирландия"},
    {"Portugal", "Португалия"},
    {"Northern Spain", "Сев. Испания"},
    {"Castile", "Кастилия"},
    {"Aragon-Catalonia", "Арагон-Каталония"},
    {"Southern Spain", "Юж. Испания"},
    {"Andalusia", "Андалусия"},
    {"Valencia", "Валенсия"},
    {"Western France", "Зап. Франция"},
    {"Brittany", "Бретань"},
    {"Ile-de-France", "Иль-де-Франс"},
    {"Orleanais", "Орлеане"},
    {"Alsace-Lorraine", "Эльзас-Лотарингия"},
    {"Burgundy", "Бургундия"},
    {"Southern France", "Юж. Франция"},
    {"Auvergne", "Овернь"},
    {"Aquitaine", "Аквитания"},
    {"Gascony", "Гасконь"},
    {"Belgium", "Бельгия"},
    {"Netherlands", "Нидерланды"},
    {"Switzerland", "Швейцария"},
    {"Rhineland", "Рейнланд"},
    {"Westphalia", "Вестфалия"},
    {"Hannover", "Ганновер"},
    {"Oldenburg", "Ольденбург"},
    {"Bavaria", "Бавария"},
    {"Swabia", "Швабия"},
    {"Brandenburg", "Бранденбург"},
    {"Mecklenburg", "Мекленбург"},
    {"Silesia", "Силезия"},
    {"Lower Silesia", "Ниж. Силезия"},
    {"Bohemia", "Богемия"},
    {"Moravia", "Моравия"},
    {"Austria", "Австрия"},
    {"Styria", "Штирия"},
    {"East Prussia", "Вост. Пруссия"},
    {"Masuria", "Мазурия"},
    {"Northern Italy", "Сев. Италия"},
    {"Lombardy", "Ломбардия"},
    {"Venetia", "Венеция"},
    {"Southern Italy", "Юж. Италия"},
    {"Latium-Tuscany", "Лацио-Тоскана"},
    {"Naples", "Неаполь"},
    {"Sicily", "Сицилия"},
    {"Denmark", "Дания"},
    {"Norway", "Норвегия"},
    {"Southern Norway", "Юж. Норвегия"},
    {"Northern Norway", "Сев. Норвегия"},
    {"Sweden", "Швеция"},
    {"Southern Sweden", "Юж. Швеция"},
    {"Northern Sweden", "Сев. Швеция"},
    {"Southern Finland", "Юж. Финляндия"},
    {"Central Finland", "Центр. Финляндия"},
    {"Karelia", "Карелия"},
    {"Danzig Corridor", "Данцигский коридор"},
    {"Pomerelia", "Померелия"},
    {"Warsaw", "Варшава"},
    {"Greater Poland", "Вел. Польша"},
    {"Krakow", "Краков"},
    {"Galicia", "Галиция"},
    {"Baltic States", "Прибалтика"},
    {"Lithuania-Latvia", "Литва-Латвия"},
    {"Estonia", "Эстония"},
    {"Hungary", "Венгрия"},
    {"Transylvania", "Трансильвания"},
    {"Wallachia", "Валахия"},
    {"Moldavia", "Молдавия"},
    {"Central Greece", "Центр. Греция"},
    {"Macedonia-Thrace", "Македония-Фракия"},
    {"Western Turkey", "Зап. Турция"},
    {"Eastern Anatolia", "Вост. Анатолия"},
    {"Murmansk", "Мурманск"},
    {"Volga-Gorky", "Волга-Горький"},
    {"Kiev", "Киев"},
    {"Western Belarus", "Зап. Беларусь"},
    {"Smolensk", "Смоленск"},
    {"Vitebsk-Minsk", "Витебск-Минск"},
    {"Pskov-Novgorod", "Псков-Новгород"},
    {"Kharkov", "Харьков"},
    {"Donbass", "Донбасс"},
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
    {"Highlands", "Хайлендс"},
    {"Wales-West", "Уэльс и Запад"},
    {"Yorkshire", "Йоркшир"},
    {"Piedmont", "Пьемонт"},
    {"Tuscany", "Тоскана"},
    {"Emilia-Romagna", "Эмилия-Романья"},
    {"Calabria", "Калабрия"},
    {"Galicia-Leon", "Галисия-Леон"},
    {"Extremadura", "Эстремадура"},
    {"Catalonia", "Каталония"},
    {"Aegean Turkey", "Эгейская Турция"},
    {"Kurdistan-Van", "Курдистан-Ван"},
    {"Banat", "Банат"},
    {"Dobruja", "Добруджа"},
    {"Ostrobothnia", "Остроботния"},
    {"Lapland", "Лапландия"},
    {"Bosnia", "Босния"},
    {"Montenegro-Kosovo", "Черногория-Косово"},
    {"Thrace", "Фракия"},
    {"Vestlandet", "Вестланн"},
    {"Finnmark", "Финнмарк"},
    {"Gotaland", "Гёталанд"},
    {"Norrland", "Норрланд"},
    {"Latvia", "Латвия"},
    {"Transdanubia", "Задунайщина"},
    {"Eastern Bulgaria", "Вост. Болгария"},
    {"Northern Portugal", "Сев. Португалия"},
    {"Wallonia", "Валлония"},
    {"Friesland", "Фрисландия"},
    {"Romandy", "Романдия"},
    {"Arkhangelsk-Komi", "Архангельск-Коми"},
    {"Northern Urals", "Северный Урал"},
    {"Kazan-Vyatka", "Казань-Вятка"},
    {"Middle Urals", "Средний Урал"},
    {"Kuybyshev", "Куйбышев"},
    {"Tyumen-Tobolsk", "Тюмень-Тобольск"},
    {"Omsk-Novosibirsk", "Омск-Новосибирск"},
    {"Yenisey-Krasnoyarsk", "Енисей-Красноярск"},
    {"Irkutsk-Baikal", "Иркутск-Байкал"},
    {"Yakutia", "Якутия"},
    {"Chita-Transbaikal", "Чита-Забайкалье"},
    {"Magadan-Okhotsk", "Магадан-Охотск"},
    {"Khabarovsk-Amur", "Хабаровск-Амур"},
    {"Alma-Ata", "Алма-Ата"},
    {"Vladivostok-Primorye", "Владивосток-Приморье"},
    {"Polesie", "Полесье"},
    {"Volhynia", "Волынь"},
    {"Bryansk-Gomel", "Брянск-Гомель"},
    {"Southern Urals", "Южный Урал"},
    {"Volga-Saratov", "Волга-Саратов"},
    {"Stalingrad", "Сталинград"},
    {"West Kazakhstan", "Зап. Казахстан"},
    {"Caucasus", "Кавказ"},
    {"Baku", "Баку"},
    {"Syria-Levant", "Сирия-Левант"},
    {"Mosul", "Мосул"},
    {"Baghdad", "Багдад"},
    {"Tabriz", "Тебриз"},
    {"Khuzestan", "Хузестан"},
    {"Tehran", "Тегеран"},
    {"Riyadh", "Эр-Рияд"},
    {"Al-Hasa", "Эль-Хаса"},
    {"Kabul", "Кабул"},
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
    {"BUILD", "СТРОЙКА"},
    {"RESEARCH", "ИССЛЕДОВАНИЯ"},
    {"MORALE", "ДУХ"},
    {"EMBARGO", "ЭМБАРГО"},
    {"TRADE", "ТОРГОВЛЯ"},
    {"DECISION", "РЕШЕНИЕ"},
};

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

const char *i18n_nation_name(const char *tag, const char *fallback) {
    return lookup_ru(NATION_RU, sizeof(NATION_RU) / sizeof(NATION_RU[0]), tag, fallback);
}

const char *i18n_nation_short(const char *tag) {
    return lookup_ru(NATION_SHORT_RU, sizeof(NATION_SHORT_RU) / sizeof(NATION_SHORT_RU[0]), tag, tag);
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

const char *i18n_map_mode_name(int mode) {
    switch (mode) {
        case MAP_MODE_POLITICAL:  return i18n_t("Political", "Политич.");
        case MAP_MODE_SUPPLY:     return i18n_t("Supply", "Снабжение");
        case MAP_MODE_ESCALATION: return i18n_t("Escalation", "Эскалац.");
        case MAP_MODE_RESOURCES:  return i18n_t("Resources", "Ресурсы");
        case MAP_MODE_NAVY:       return i18n_t("Navy", "Флот");
        case MAP_MODE_AIR:        return i18n_t("Air", "Воздух");
        default:                  return i18n_t("Political", "Политич.");
    }
}

const char *i18n_unit_code(const char *tpl_name) {
    if (!tpl_name) return i18n_t("INF", "ПЕХ");
    if (strstr(tpl_name, "Panzer"))    return i18n_t("ARM", "ТНК");
    if (strstr(tpl_name, "Motorized")) return i18n_t("MOT", "МОТ");
    if (strstr(tpl_name, "Mountain"))  return i18n_t("MTN", "ГОР");
    if (strstr(tpl_name, "Garrison"))  return i18n_t("GAR", "ГАР");
    return i18n_t("INF", "ПЕХ");
}

static const char *lookup_nation_fullname_ru(const char *eng_name) {
    return lookup_ru(NATION_FULLNAME_RU, sizeof(NATION_FULLNAME_RU) / sizeof(NATION_FULLNAME_RU[0]),
                     eng_name, eng_name);
}

void i18n_format_event_desc(const char *raw, char *out, int out_sz) {
    if (!out || out_sz <= 0) return;
    if (!raw) {
        out[0] = '\0';
        return;
    }
    if (g_lang != LANG_RU) {
        snprintf(out, (size_t)out_sz, "%s", raw);
        return;
    }

    const char *enc = strstr(raw, " lost a division in an encirclement");
    if (enc) {
        char tag[16] = {0};
        size_t lt = (size_t)(enc - raw);
        if (lt < sizeof(tag)) {
            memcpy(tag, raw, lt);
            snprintf(out, (size_t)out_sz, "%s потеряла дивизию в котле (-2.0 духа)",
                     i18n_nation_short(tag));
            return;
        }
    }

    const char *rd = strstr(raw, " rallied in defense");
    if (rd) {
        char tag[16] = {0};
        size_t lt = (size_t)(rd - raw);
        if (lt < sizeof(tag)) {
            memcpy(tag, raw, lt);
            snprintf(out, (size_t)out_sz, "%s сплотилась для обороны (+5.0 базы духа)",
                     i18n_nation_short(tag));
            return;
        }
    }

    const char *rt = strstr(raw, " rallied against threat");
    if (rt) {
        char tag[16] = {0};
        size_t lt = (size_t)(rt - raw);
        if (lt < sizeof(tag)) {
            memcpy(tag, raw, lt);
            snprintf(out, (size_t)out_sz, "%s сплотилась перед угрозой (+5.0 базы духа)",
                     i18n_nation_short(tag));
            return;
        }
    }

    const char *cc = strstr(raw, " collapsed and capitulated!");
    if (cc) {
        const char *lp = strrchr(raw, '(');
        const char *rp = strrchr(raw, ')');
        if (lp && rp && rp > lp && (size_t)(rp - lp - 1) < 12) {
            char tag[16] = {0};
            memcpy(tag, lp + 1, (size_t)(rp - lp - 1));
            snprintf(out, (size_t)out_sz, "%s рухнула из-за коллапса боевого духа!",
                     i18n_nation_name(tag, tag));
            return;
        }
    }

    const char *ur = strstr(raw, " upgraded railway ");
    if (ur) {
        char tag[16] = {0}, pa[64] = {0}, pb[64] = {0};
        size_t lt = (size_t)(ur - raw);
        const char *sep = strstr(ur + 18, " - ");
        if (lt < sizeof(tag) && sep) {
            memcpy(tag, raw, lt);
            size_t la = (size_t)(sep - (ur + 18));
            if (la < sizeof(pa)) {
                memcpy(pa, ur + 18, la);
                snprintf(pb, sizeof(pb), "%s", sep + 3);
                snprintf(out, (size_t)out_sz, "%s улучшила ж/д %s ↔ %s",
                         i18n_nation_short(tag),
                         i18n_province_name(pa),
                         i18n_province_name(pb));
                return;
            }
        }
    }

    const char *ff = strstr(raw, " finished +1 ");
    const char *fin = ff ? strstr(ff, " factory in ") : NULL;
    if (ff && fin) {
        char tag[16] = {0};
        size_t lt = (size_t)(ff - raw);
        if (lt < sizeof(tag)) {
            memcpy(tag, raw, lt);
            bool is_hub = strstr(ff, "HUB") != NULL;
            bool is_infra = strstr(ff, "INFRA") != NULL;
            bool is_mil = strstr(ff, "MIL") != NULL;
            const char *pname = fin + 12;
            snprintf(out, (size_t)out_sz, "%s построила %s в %s",
                     i18n_nation_short(tag),
                     is_hub ? "центр снабжения"
                            : (is_infra ? "+1 ур. инфраструктуры"
                                        : (is_mil ? "+1 военный завод" : "+1 гражданскую фабрику")),
                     i18n_province_name(pname));
            return;
        }
    }

    if (strstr(raw, "01.01.39: Tense peace in Europe as nations rearm.") != NULL) {
        snprintf(out, (size_t)out_sz,
                 "01.01.39: Напряжённый мир в Европе — державы перевооружаются.");
        return;
    }

    if (strstr(raw, "Germany invades Poland") != NULL) {
        snprintf(out, (size_t)out_sz,
                 "01.09.39: Германия вторглась в Польшу. Британия и Франция объявили войну Германии.");
        return;
    }

    const char *cap = strstr(raw, " captured ");
    const char *frm = cap ? strstr(cap + 10, " from ") : NULL;
    if (cap && frm) {
        char t1[16] = {0}, prov[80] = {0}, t2[16] = {0};
        size_t l1 = (size_t)(cap - raw);
        size_t lp = (size_t)(frm - (cap + 10));
        if (l1 < sizeof(t1) && lp < sizeof(prov)) {
            memcpy(t1, raw, l1);
            memcpy(prov, cap + 10, lp);
            snprintf(t2, sizeof(t2), "%s", frm + 6);
            snprintf(out, (size_t)out_sz, "%s захватила %s у %s",
                     i18n_nation_short(t1), i18n_province_name(prov), i18n_nation_short(t2));
            return;
        }
    }

    const char *hc = strstr(raw, " has capitulated!");
    if (hc) {
        const char *lp = strrchr(raw, '(');
        const char *rp = strrchr(raw, ')');
        if (lp && rp && rp > lp && (size_t)(rp - lp - 1) < 12) {
            char tag[16] = {0};
            memcpy(tag, lp + 1, (size_t)(rp - lp - 1));
            snprintf(out, (size_t)out_sz, "%s капитулировала!", i18n_nation_name(tag, tag));
            return;
        }
    }

    const char *dw = strstr(raw, " declared war on ");
    if (dw) {
        char n1[80] = {0}, n2[80] = {0};
        size_t l1 = (size_t)(dw - raw);
        if (l1 < sizeof(n1)) {
            memcpy(n1, raw, l1);
            snprintf(n2, sizeof(n2), "%s", dw + 17);
            size_t l2 = strlen(n2);
            if (l2 > 0 && n2[l2 - 1] == '!') n2[l2 - 1] = '\0';
            snprintf(out, (size_t)out_sz, "%s объявила войну: %s!",
                     lookup_nation_fullname_ru(n1), lookup_nation_fullname_ru(n2));
            return;
        }
    }

    const char *fa = strstr(raw, " formed an alliance with ");
    if (fa) {
        char n1[80] = {0}, n2[80] = {0};
        size_t l1 = (size_t)(fa - raw);
        if (l1 < sizeof(n1)) {
            memcpy(n1, raw, l1);
            snprintf(n2, sizeof(n2), "%s", fa + 25);
            size_t l2 = strlen(n2);
            if (l2 > 0 && n2[l2 - 1] == '.') n2[l2 - 1] = '\0';
            snprintf(out, (size_t)out_sz, "%s заключила союз: %s.",
                     lookup_nation_fullname_ru(n1), lookup_nation_fullname_ru(n2));
            return;
        }
    }

    const char *sp = strstr(raw, " signed peace with ");
    if (sp) {
        char n1[80] = {0}, n2[80] = {0};
        size_t l1 = (size_t)(sp - raw);
        if (l1 < sizeof(n1)) {
            memcpy(n1, raw, l1);
            snprintf(n2, sizeof(n2), "%s", sp + 19);
            size_t l2 = strlen(n2);
            if (l2 > 0 && n2[l2 - 1] == '.') n2[l2 - 1] = '\0';
            snprintf(out, (size_t)out_sz, "%s подписала мир: %s.",
                     lookup_nation_fullname_ru(n1), lookup_nation_fullname_ru(n2));
            return;
        }
    }

    snprintf(out, (size_t)out_sz, "%s", raw);
}
