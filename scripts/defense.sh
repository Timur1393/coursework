#!/bin/sh
set -eu
project=${RENTAL_DEFENSE_PROJECT:-rental-defense}
compose() {
    if docker compose version >/dev/null 2>&1; then
        docker compose -p "$project" -f compose.yaml -f compose.web.yaml "$@"
    else
        docker-compose -p "$project" -f compose.yaml -f compose.web.yaml "$@"
    fi
}
case "${1:-}" in
    start)
        sh scripts/setup.sh
        if [ -n "${2:-}" ]; then
            export RENTAL_AUDIENCE_BIND=0.0.0.0
        fi
        compose up -d --build
        printf 'Рабочее место: http://127.0.0.1:%s/\n' "${RENTAL_WORK_PORT:-8040}"
        if [ -n "${2:-}" ]; then
            url="http://$2:${RENTAL_AUDIENCE_PORT:-8041}/"
            compose exec -T audience qrencode -m 4 -s 12 -o - "$url" > QR-защита.png
            printf 'Доступ аудитории: %s\nQR-код: QR-защита.png\n' "$url"
        else
            printf 'Проверка доступа аудитории: http://127.0.0.1:%s/\n' "${RENTAL_AUDIENCE_PORT:-8041}"
        fi
        ;;
    stop) compose stop ;;
    status) compose ps ;;
    logs) compose logs --tail 50 app audience db ;;
    *) printf 'Использование: sh scripts/defense.sh start [локальный_IP] | stop | status | logs\n'; exit 2 ;;
esac
