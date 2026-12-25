#!/bin/sh
# Контрольный пример запускается в собственной базе. Рабочий том не затрагивается.
set -eu
sh scripts/setup.sh >&2
project="rental-demo-$$"
compose() {
    if docker compose version >/dev/null 2>&1; then
        docker compose -p "$project" "$@"
    else
        docker-compose -p "$project" "$@"
    fi
}
umask 077
output=$(mktemp)
cleanup() { compose down -v >&2; rm -f "$output"; }
trap cleanup 0
compose build app >&2
admin_pass=$(openssl rand -hex 16)
operator_pass=$(openssl rand -hex 16)
printf '%s\n' admin "$admin_pass" "$admin_pass" admin "$admin_pass" \
    'Создать реестр' Список Добавить 101 'Bosch GBH 2-26 RE' Перфоратор 500 \
    Добавить 102 'ЗУБР ЗЛ-570Э' Электролобзик 400 Список \
    'Создать пользователя' оператор operator "$operator_pass" "$operator_pass" \
    'Сменить пользователя' operator "$operator_pass" Выдать 101 D-17 Да \
    Отобрать 'Открыть отбор' Вернуть 101 Да Список 'Открыть отбор' Изменить Выход |
    compose run --rm -T app > "$output"
if [ "${1:-}" = "--full" ]; then
    cat "$output"
else
    awk '/Реестр создан|Реестр пуст|Карточка добавлена|Экземпляр выдан по договору|Отбор сохранён|Возврат сохранён|Недостаточно прав/ {
        match($0, /Реестр создан|Реестр пуст|Карточка добавлена|Экземпляр выдан по договору|Отбор сохранён|Возврат сохранён|Недостаточно прав/)
        print substr($0, RSTART); next
    }
    /^1 \||^2 \|/ { print }
    ' "$output"
fi
