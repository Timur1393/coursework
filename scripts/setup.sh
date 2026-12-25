#!/bin/sh
set -eu
umask 077
if [ -e .env ]; then
    if ! grep -q '^RENTAL_GUEST_PASSWORD=' .env; then
        guest_password=$(openssl rand -hex 32)
        printf '\nRENTAL_GUEST_PASSWORD=%s\n' "$guest_password" >> .env
    fi
    echo 'Файл .env подготовлен'
    exit 0
fi
owner_password=$(openssl rand -hex 32)
app_password=$(openssl rand -hex 32)
guest_password=$(openssl rand -hex 32)
set -C
printf 'DB_OWNER_PASSWORD=%s\nRENTAL_PASSWORD=%s\nRENTAL_GUEST_PASSWORD=%s\n' "$owner_password" "$app_password" "$guest_password" > .env
