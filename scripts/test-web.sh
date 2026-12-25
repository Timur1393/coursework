#!/bin/sh
# Изолированный тест HTTP. После завершения удаляется только тестовый проект.
set -eu
umask 077
work=$(mktemp -d)
project="rental-web-test-$(openssl rand -hex 6)"
export RENTAL_WORK_PORT=19140 RENTAL_AUDIENCE_PORT=19141 RENTAL_AUDIENCE_BIND=127.0.0.1
compose() {
    if docker compose version >/dev/null 2>&1; then
        docker compose -p "$project" -f compose.yaml -f compose.web.yaml "$@"
    else
        docker-compose -p "$project" -f compose.yaml -f compose.web.yaml "$@"
    fi
}
cleanup() {
    compose down -v
    rm -f "$work/admin" "$work/operator" "$work/result"
    rmdir "$work"
}
sh scripts/setup.sh
trap cleanup EXIT
compose up -d --build
staff=http://127.0.0.1:19140/api
guest=http://127.0.0.1:19141/api
for url in "$staff/session" "$guest/session"; do
    curl -fsS --retry 8 --retry-connrefused --retry-delay 1 "$url" >/dev/null
done
post() {
    status=$(curl -sS -b "$work/$1" -c "$work/$1" -o "$work/result" -w '%{http_code}' \
        -H 'Content-Type: application/json' -H 'X-Rental-Request: 1' -d "$3" "$staff/$2")
    if [ "$status" != "$4" ]; then
        echo "Ошибка $2. Ожидался HTTP $4, получен $status" >&2
        exit 1
    fi
}
password=$(openssl rand -hex 16)
post admin login "{\"login\":\"admin\",\"password\":\"$password\"}" 200
post admin change '{"action":"add","inventory":"101","name":"Bosch GBH 2-26 RE","category":"Перфоратор","rate":"500"}' 200
post admin change '{"action":"add","inventory":"102","name":"ЗУБР ЗЛ-570Э","category":"Электролобзик","rate":"400"}' 200
password=$(openssl rand -hex 16)
post admin staff "{\"login\":\"operator\",\"password\":\"$password\",\"admin\":false}" 200
post operator login "{\"login\":\"operator\",\"password\":\"$password\"}" 200
post operator change '{"action":"add"}' 403
key=$(curl -fsS -b "$work/operator" "$staff/catalog?q=%23101" | jq -er '.items | select(length==1) | .[0].key')
issue=$(jq -cn --arg k "$key" '{action:"issue",key:$k,contract:"D-17"}')
post operator change "$issue" 200
post operator change "$issue" 409
curl -fsS "$guest/catalog" | jq -e '(.items|length)==2 and (.items[0].state=="Выдано") and all(.items[]; has("key")==false and has("id")==false and has("contract")==false)' >/dev/null
post operator change '{"action":"snapshot"}' 200
post operator change "$(jq -cn --arg k "$key" '{action:"return",key:$k}')" 200
curl -fsS "$guest/catalog" | jq -e '.items | length==2 and all(.state=="Свободно")' >/dev/null
curl -fsS "$guest/catalog?view=saved&export=json" | jq -e 'map(.name)==["ЗУБР ЗЛ-570Э"]' >/dev/null
curl -fsS "$guest/catalog?view=saved&export=csv" > "$work/result"
test "$(wc -l < "$work/result")" -eq 2
grep -q 'ЗУБР ЗЛ-570Э' "$work/result"
echo 'Пройдены вход, проверка ролей, поиск, выдача, отказ в повторной выдаче, возврат, отбор и обе выгрузки.'

[ "${1:-}" = "--load" ] || exit 0
compose exec -T db psql -U postgres -d rental -v ON_ERROR_STOP=1 <<'SQL'
INSERT INTO equipment(id,name,category,rate,changed_by)
 SELECT i+1000, 'Проверка '||i, 'Тест', 420, 'admin' FROM generate_series(1,999998) AS i;
SQL
curl -fsS "$guest/catalog?page=50000" |
    jq -e '(.items|length)==20 and .items[-1].row==1000000 and (.more|not)' >/dev/null
curl -fsS "$guest/catalog?q=999998" |
    jq -e '[.items[].name]==["Проверка 999998"]' >/dev/null
test "$(curl -sS -o /dev/null -w '%{http_code}' "$guest/catalog?export=csv")" = 422
pids=""
for i in $(seq 1 32); do
    (curl -fsS --max-time 20 "$guest/catalog?page=$i" |
        jq -e --argjson page "$i" '(.items|length)==20 and .items[-1].row==($page*20)' >/dev/null) &
    pids="$pids $!"
done
failed=0
for pid in $pids; do
    wait "$pid" || failed=1
done
test "$failed" -eq 0
echo 'Пройдены проверка миллиона строк, поиск, ограничение экспорта и 32 параллельных запроса.'
