# Cartograph — Europe 1939 (C11 + SQLite3 + Raylib)

Упрощённая глобальная стратегия в духе Hearts of Iron IV (Европа, 1939 год), где SQLite3 выступает единым источником истины (Single Source of Truth) для карты, экономики, дипломатии, производства, боевой обстановки и снабжения.

## Зависимости (Ubuntu / Debian)

Для **Этапа 1** (БД, SQL-схема, сид карты и тесты ядра SQLite3):
```bash
sudo apt update
sudo apt install -y build-essential libsqlite3-dev
```

Для **Этапов 2–4** (графический интерфейс и карта на Raylib):
```bash
sudo apt install -y libraylib-dev libgl1-mesa-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
```
*(Если пакет `libraylib-dev` отсутствует в вашей версии Ubuntu, соберите Raylib 5.x из исходников через CMake с `BUILD_SHARED_LIBS=ON`.)*

## Структура проекта

```text
Cartograph/
├── Makefile
├── README.md
├── sql/
│   ├── schema.sql        # Схема БД, индексы, VIEW и TRIGGER
│   └── seed_europe.sql   # Европа 1939: 23 страны, 56 провинций, граф смежности, юниты
├── src/
│   ├── db/               # Слой работы с SQLite3 (WAL, FK, ACID, Recursive CTE)
│   ├── engine/           # (Этап 3–4) Тики симуляции, бои, движение, ИИ
│   └── ui/               # (Этап 2–4) Карта Raylib, камера, HUD и панели
└── tests/
    └── test_db.c         # Тест схемы, триггеров, представлений и CTE котлов
```

## Сборка и запуск тестов (Этап 1)

```bash
make test
```
