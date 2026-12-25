#!/bin/sh
set -eu
psql -v ON_ERROR_STOP=1 --username "$POSTGRES_USER" --dbname "$POSTGRES_DB" <<'SQL'
\getenv app_password RENTAL_PASSWORD
CREATE ROLE rental_app LOGIN PASSWORD :'app_password';
REVOKE CREATE ON SCHEMA public FROM PUBLIC;
SQL
psql -v ON_ERROR_STOP=1 --username "$POSTGRES_USER" --dbname "$POSTGRES_DB" -f /opt/rental/schema.sql
psql -v ON_ERROR_STOP=1 --username "$POSTGRES_USER" --dbname "$POSTGRES_DB" <<'SQL'
GRANT USAGE ON SCHEMA public TO rental_app;
GRANT SELECT, INSERT, UPDATE ON staff TO rental_app;
GRANT SELECT, UPDATE ON settings TO rental_app;
GRANT SELECT, INSERT, UPDATE, DELETE ON equipment, available TO rental_app;
GRANT USAGE ON ALL SEQUENCES IN SCHEMA public TO rental_app;
SQL
psql -v ON_ERROR_STOP=1 --username "$POSTGRES_USER" --dbname "$POSTGRES_DB" <<'SQL'
\getenv guest_password RENTAL_GUEST_PASSWORD
CREATE ROLE rental_guest LOGIN PASSWORD :'guest_password';
GRANT USAGE ON SCHEMA public TO rental_guest;
CREATE VIEW public_equipment AS
 SELECT name, category, rate, contract IS NOT NULL AS issued, position FROM equipment;
CREATE VIEW public_available AS
 SELECT name, category, rate, false AS issued, position FROM available;
GRANT SELECT ON public_equipment, public_available TO rental_guest;
SQL
