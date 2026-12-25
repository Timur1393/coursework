#!/bin/sh
set -eu
sh scripts/setup.sh >&2
project="rental-test-$$"
compose() {
    if docker compose version >/dev/null 2>&1; then
        docker compose -p "$project" "$@"
    else
        docker-compose -p "$project" "$@"
    fi
}
cleanup() { compose down -v; }
trap cleanup 0
compose build app
compose run --rm -T -e RENTAL_TEST_ONLY=1 app acceptance /usr/local/bin/rental
