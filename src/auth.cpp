#include "app.hpp"
#include <algorithm>
#include <sodium.h>
using namespace std;

namespace rental {
// Читает логины, роли и проверочные строки, проверяет наличие администратора.
vector<User> users() {
    vector<User> rows;
    bool hasAdmin = false;
    for (const auto& r : query("SELECT login,password_hash,is_admin FROM staff ORDER BY login")) {
        if (!validText(r[0], 120) || r[1].rfind("$argon2id$", 0) != 0 ||
            crypto_pwhash_str_needs_rehash(r[1].c_str(), crypto_pwhash_OPSLIMIT_INTERACTIVE,
                                           crypto_pwhash_MEMLIMIT_INTERACTIVE) < 0)
            throw Error("Повреждены учётные данные");
        rows.push_back({r[0], r[1], r[2] == "t"});
        hasAdmin |= rows.back().admin;
    }
    if (!hasAdmin)
        throw Error("Требуется восстановление учётных данных");
    return rows;
}

// Добавляет подготовленную учётную запись в staff.
void insertUser(const User& u) {
    query("INSERT INTO staff(login,password_hash,is_admin) VALUES ($1,$2,$3)",
          {u.login, u.hash, u.admin ? "true" : "false"});
}

// Вводит логин и пароль и формирует строку Argon2id для выбранной роли.
User createUser(bool admin) {
    User u;
    u.admin = admin;
    u.login = field("Логин", 120);
    if (u.login == "Выход" || u.login == "Отмена")
        throw Error("Служебное имя");
    auto pass = prompt("Пароль", true), again = prompt("Повтор пароля", true);
    char hash[crypto_pwhash_STRBYTES];
    bool ok = !pass.empty() && pass == again &&
              crypto_pwhash_str_alg(hash, pass.data(), pass.size(), crypto_pwhash_OPSLIMIT_INTERACTIVE,
                                    crypto_pwhash_MEMLIMIT_INTERACTIVE, crypto_pwhash_ALG_ARGON2ID13) == 0;
    sodium_memzero(pass.data(), pass.size());
    sodium_memzero(again.data(), again.size());
    if (!ok)
        throw Error("Проверьте пароль и повтор");
    u.hash = hash;
    return u;
}

// Сопоставляет введённые данные с учётной записью.
User login() {
    auto name = prompt("Логин (или Выход)", false, false);
    if (name == "Выход")
        throw End{};
    auto rows = users();
    auto pass = prompt("Пароль", true);
    auto it = find_if(rows.begin(), rows.end(), [&](auto& u) { return u.login == name; });
    // Для неизвестного логина также выполняется одна библиотечная проверка хеша.
    auto& candidate = it == rows.end() ? rows.front() : *it;
    bool ok = crypto_pwhash_str_verify(candidate.hash.c_str(), pass.data(), pass.size()) == 0;
    sodium_memzero(pass.data(), pass.size());
    if (!ok || it == rows.end())
        throw Error("Неверный логин или пароль");
    return *it;
}

// Меняет состав сотрудников и роли с проверкой последнего администратора.
void manage(const string& cmd, User& session) {
    if (!session.admin)
        throw Error("Недостаточно прав");
    auto rows = users();
    string action = cmd;
    if (cmd == "Учётные записи") {
        for (auto& u : rows)
            cout << u.login << " | " << (u.admin ? "администратор" : "оператор") << '\n';
        action = choose("Действие", "Создать пользователя", "Назначить роль");
    }
    bool admin = choose("Роль", "администратор", "оператор") == "администратор";
    if (action == "Создать пользователя") {
        auto u = createUser(admin);
        for (auto& old : rows)
            if (old.login == u.login)
                throw Error("Логин уже существует");
        insertUser(u);
    } else {
        auto name = field("Логин", 120);
        bool found = false;
        for (auto& u : rows)
            if (u.login == name) {
                found = true;
                u.admin = admin;
            }
        if (!found)
            throw Error("Пользователь не найден");
        if (none_of(rows.begin(), rows.end(), [](auto& u) { return u.admin; }))
            throw Error("Нельзя понизить последнего администратора");
        query("UPDATE staff SET is_admin=$2 WHERE login=$1", {name, admin ? "true" : "false"});
    }
    for (auto& u : rows)
        if (u.login == session.login)
            session = u;
}
} // namespace rental
