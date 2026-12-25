BEGIN;
CREATE TABLE staff (
    login text PRIMARY KEY CHECK (octet_length(login) BETWEEN 1 AND 120 AND login ~ '[^[:space:]]'),
    password_hash text NOT NULL CHECK (password_hash LIKE '$argon2id$%'),
    is_admin boolean NOT NULL
);
CREATE TABLE settings (
    singleton boolean PRIMARY KEY DEFAULT true CHECK (singleton),
    initialized boolean NOT NULL DEFAULT false,
    registry_ready boolean NOT NULL DEFAULT false,
    snapshot_ready boolean NOT NULL DEFAULT false
);
INSERT INTO settings DEFAULT VALUES;
CREATE TABLE equipment (
    id bigint PRIMARY KEY CHECK (id BETWEEN 1 AND 4294967295),
    name text NOT NULL CHECK (octet_length(name) BETWEEN 1 AND 120 AND name ~ '[^[:space:]]'),
    category text NOT NULL CHECK (octet_length(category) BETWEEN 1 AND 60 AND category ~ '[^[:space:]]'),
    rate bigint NOT NULL CHECK (rate BETWEEN 1 AND 4294967295),
    contract text CHECK (octet_length(contract) BETWEEN 1 AND 40 AND contract ~ '[^[:space:]]'),
    position bigint GENERATED ALWAYS AS IDENTITY UNIQUE,
    changed_by text NOT NULL REFERENCES staff(login)
);
CREATE TABLE available (
    id bigint PRIMARY KEY,
    name text NOT NULL,
    category text NOT NULL,
    rate bigint NOT NULL,
    position bigint NOT NULL UNIQUE
);
COMMIT;
