#!/usr/bin/env bash
set -euo pipefail

usage() {
    printf 'Использование: %s [--build-only] [путь_к_сейву]\n' "${0##*/}"
    printf 'Собирает Arch-версию в build/arch и запускает её. --build-only: только сборка.\n'
}

build_only=false
case "${1:-}" in
    --help|-h) usage; exit 0 ;;
    --build-only) build_only=true; shift ;;
    --*) usage >&2; exit 1 ;;
esac
if (( $# > 1 )); then
    usage >&2
    exit 1
fi

for tool in make cc pkg-config; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        printf 'Не найдена команда %s. Установите зависимости:\n' "$tool" >&2
        printf 'sudo pacman -S --needed base-devel pkgconf sqlite raylib noto-fonts\n' >&2
        exit 1
    fi
done
if ! pkg-config --exists raylib sqlite3; then
    printf 'Не найдены raylib или sqlite3. Установите зависимости:\n' >&2
    printf 'sudo pacman -S --needed base-devel pkgconf sqlite raylib noto-fonts\n' >&2
    exit 1
fi

if [[ -z "${CARTOGRAPH_FONT:-}" ]]; then
    for font in \
        /usr/share/fonts/noto/NotoSans-Regular.ttf \
        /usr/share/fonts/TTF/DejaVuSans.ttf \
        /usr/share/fonts/liberation/LiberationSans-Regular.ttf; do
        if [[ -r "$font" ]]; then
            CARTOGRAPH_FONT=$font
            break
        fi
    done
fi
if [[ -z "${CARTOGRAPH_FONT:-}" ]] && command -v fc-match >/dev/null 2>&1; then
    CARTOGRAPH_FONT=$(fc-match -f '%{file}' 'sans:lang=ru')
fi
if [[ -z "${CARTOGRAPH_FONT:-}" || ! -r "$CARTOGRAPH_FONT" ]]; then
    printf 'Не найден шрифт. Установите noto-fonts или укажите CARTOGRAPH_FONT=/путь/к/шрифту.ttf\n' >&2
    exit 1
fi
# Resolve paths before changing directory, so callers may run this script from anywhere.
export CARTOGRAPH_FONT
CARTOGRAPH_FONT=$(realpath -- "$CARTOGRAPH_FONT")
if (( ${#CARTOGRAPH_FONT} >= 4096 )); then
    printf 'Слишком длинный путь CARTOGRAPH_FONT.\n' >&2
    exit 1
fi
save_args=()
if (( $# == 1 )); then
    save_args+=("$(realpath -m -- "$1")")
fi
project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
cd -- "$project_dir"

printf 'Шрифт: %s\n' "$CARTOGRAPH_FONT"
make BUILD_DIR=build/arch CC=cc \
    CFLAGS='-std=c11 -Wall -Wextra -O2 -Isrc -DCARTOGRAPH_ARCH' \
    RAYLIB_CFLAGS="$(pkg-config --cflags raylib sqlite3)" \
    SQLITE_LIBS="$(pkg-config --libs sqlite3)" \
    RAYLIB_LIBS="$(pkg-config --libs raylib) -lm" \
    build/arch/cartograph

if ! "$build_only"; then
    exec ./build/arch/cartograph "${save_args[@]}"
fi
