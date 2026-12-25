#include "app.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <httplib.h>
#include <mutex>
#include <nlohmann/json.hpp>
#include <sodium.h>
#include <unordered_map>

using namespace std;
using namespace rental;
using Json = nlohmann::json;
using Clock = chrono::steady_clock;

namespace {
struct Session {
    string login;
    Clock::time_point expires;
};

mutex database;
unordered_map<string, Session> sessions;
unordered_map<string, Clock::time_point> attempts;
array<unsigned char, crypto_secretbox_KEYBYTES> referenceKey{};

struct HttpError {
    int status;
    string message;
};

string token() {
    unsigned char bytes[32];
    randombytes_buf(bytes, sizeof bytes);
    char hex[65];
    sodium_bin2hex(hex, sizeof hex, bytes, sizeof bytes);
    return hex;
}

void json(httplib::Response& response, const Json& body, int status = 200) {
    response.status = status;
    response.set_content(body.dump(), "application/json; charset=utf-8");
}

string cookie(const httplib::Request& request) {
    const string header = request.get_header_value("Cookie");
    const auto at = header.find("rental_session=");
    if (at == string::npos || (at && header[at - 1] != ' '))
        return {};
    return header.substr(at + 15, 64);
}

string field(const Json& body, const char* key, size_t max, const char* label) {
    string value = body.value(key, "");
    if (!validText(value, max))
        throw HttpError{422, string("Проверьте поле «") + label + "»."};
    return value;
}

uint32_t number(const string& digits) {
    uint32_t value = 0;
    auto parsed = from_chars(digits.data(), digits.data() + digits.size(), value);
    if (parsed.ec != errc{} || parsed.ptr != digits.data() + digits.size() || !value)
        throw HttpError{422, "Введите целое число от 1 до 4 294 967 295."};
    return value;
}

// Передаём браузеру непрозрачный ключ действия вместо первичного ключа БД.
string seal(const string& id) {
    vector<unsigned char> data(crypto_secretbox_NONCEBYTES + crypto_secretbox_MACBYTES + id.size());
    randombytes_buf(data.data(), crypto_secretbox_NONCEBYTES);
    crypto_secretbox_easy(data.data() + crypto_secretbox_NONCEBYTES,
                          reinterpret_cast<const unsigned char*>(id.data()), id.size(), data.data(),
                          referenceKey.data());
    string hex(data.size() * 2 + 1, '\0');
    sodium_bin2hex(hex.data(), hex.size(), data.data(), data.size());
    hex.pop_back();
    return hex;
}

string unseal(const string& hex) {
    const size_t overhead = crypto_secretbox_NONCEBYTES + crypto_secretbox_MACBYTES;
    if (hex.size() <= overhead * 2 || hex.size() > (overhead + 10) * 2)
        throw HttpError{422, "Выберите карточку заново."};
    vector<unsigned char> data(hex.size() / 2);
    size_t size = 0;
    if (sodium_hex2bin(data.data(), data.size(), hex.data(), hex.size(), nullptr, &size, nullptr) ||
        size <= overhead)
        throw HttpError{422, "Выберите карточку заново."};
    string id(size - overhead, '\0');
    if (crypto_secretbox_open_easy(reinterpret_cast<unsigned char*>(id.data()),
                                   data.data() + crypto_secretbox_NONCEBYTES,
                                   size - crypto_secretbox_NONCEBYTES, data.data(), referenceKey.data()))
        throw HttpError{422, "Выберите карточку заново."};
    return id;
}

optional<User> currentUser(const httplib::Request& request) {
    auto entry = sessions.find(cookie(request));
    if (entry == sessions.end() || entry->second.expires <= Clock::now())
        return nullopt;
    auto rows = query("SELECT login,is_admin FROM staff WHERE login=$1", {entry->second.login});
    if (rows.empty())
        return nullopt;
    return User{rows.front()[0], {}, rows.front()[1] == "t"};
}

string hashPassword(string& password) {
    if (password.size() < 8 || password.size() > 128)
        throw HttpError{422, "Введите пароль длиной от 8 до 128 байт."};
    char hash[crypto_pwhash_STRBYTES];
    auto result = crypto_pwhash_str(hash, password.data(), password.size(),
                                    crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE);
    sodium_memzero(password.data(), password.size());
    if (result != 0)
        throw HttpError{503, "Не удалось создать пароль. Повторите позже."};
    return hash;
}

string loginName(const Json& body) {
    auto name = field(body, "login", 120, "Логин");
    if (name == "Выход" || name == "Отмена")
        throw HttpError{422, "Выберите другой логин."};
    return name;
}

void requireAdmin(const User& user) {
    if (!user.admin)
        throw HttpError{403, "Недостаточно прав."};
}

string safeCsv(string value) {
    if (!value.empty() && string("=+-@\t\r\n").find(value.front()) != string::npos)
        value.insert(value.begin(), '\'');
    string quoted = "\"";
    for (char c : value) {
        if (c == '"')
            quoted += '"';
        quoted += c;
    }
    return quoted + '"';
}

string param(const httplib::Request& request, const char* key) {
    return request.has_param(key) ? request.get_param_value(key) : "";
}

void catalog(const httplib::Request& request, httplib::Response& response, bool audience) {
    const bool saved = param(request, "view") == "saved";
    const string search = param(request, "q");
    if (!search.empty() && !validText(search, 120))
        throw HttpError{422, "Проверьте строку поиска."};
    const string status = param(request, "status");
    const bool exact = !audience && search.size() > 1 && search[0] == '#' &&
                       search.find_first_not_of("0123456789", 1) == string::npos;
    string order = "position";
    if (!audience && param(request, "sort") == "tag")
        order = "id";
    if (!audience && param(request, "sort") == "tagDesc")
        order = "id DESC";
    if (param(request, "sort") == "cheap")
        order = audience ? "rate,position" : "rate,id";
    if (param(request, "sort") == "expensive")
        order = audience ? "rate DESC,position" : "rate DESC,id";

    string from;
    if (audience)
        from = saved ? "public_available" : "public_equipment";
    else
        from =
            saved
                ? "(SELECT id,name,category,rate,false AS issued,position,NULL::text AS contract FROM available) "
                  "AS items"
                : "(SELECT id,name,category,rate,contract IS NOT NULL AS issued,position,contract "
                  "FROM equipment) AS items";

    const string format = param(request, "export");
    const int limit = format.empty() ? 20 : 10000;
    const auto pageInput = param(request, "page");
    const auto page = pageInput.empty() ? 1 : number(pageInput);
    if (page > 50000)
        throw HttpError{422, "Сузьте поиск, чтобы открыть записи."};
    const auto offset = format.empty() ? (page - 1) * 20 : 0;
    const string condition =
        string(exact ? " WHERE id=$1::bigint"
                     : " WHERE ($1='' OR strpos(lower(name||' '||category),lower($1))>0)") +
        " AND ($2='' OR issued=($2='issued'))";
    auto rows =
        query("SELECT name,category,rate,issued" + string(audience ? "" : ",id::text,contract") + " FROM " +
                  from + condition + " ORDER BY " + order + " LIMIT $3::integer OFFSET $4::integer",
              {exact ? to_string(number(search.substr(1))) : search, status, to_string(limit + 1),
               to_string(offset)});
    const bool more = rows.size() > size_t(limit);
    if (!format.empty() && more)
        throw HttpError{422, "Уточните фильтр. За один раз можно выгрузить до 10 000 строк."};
    if (more)
        rows.pop_back();
    Json items = Json::array();
    string csv = "\xef\xbb\xbfНомер строки,Название,Категория,Тариф за сутки,Состояние\r\n";
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const string state = row[3] == "t" ? "Выдано" : "Свободно";
        Json item{{"row", offset + i + 1},
                  {"name", row[0]},
                  {"category", row[1]},
                  {"rate", number(row[2])},
                  {"state", state}};
        if (!audience && !saved && format.empty()) {
            item["key"] = seal(row[4]);
            if (row[3] == "t")
                item["contract"] = row[5];
        }
        if (format == "csv")
            csv += to_string(i + 1) + "," + safeCsv(row[0]) + "," + safeCsv(row[1]) + "," + row[2] + "," +
                   safeCsv(state) + "\r\n";
        else
            items.push_back(item);
    }
    if (format == "csv") {
        response.set_header("Content-Disposition", "attachment; filename=equipment.csv");
        response.set_content(csv, "text/csv; charset=utf-8");
    } else if (format == "json") {
        response.set_header("Content-Disposition", "attachment; filename=equipment.json");
        json(response, items);
    } else {
        json(response, {{"items", items}, {"page", page}, {"more", more}});
    }
}

void change(const Json& body, const User& user) {
    const string action = body.value("action", "");
    if (action == "snapshot") {
        transaction([] {
            query("LOCK TABLE available IN SHARE ROW EXCLUSIVE MODE");
            query("DELETE FROM available");
            query("INSERT INTO available(id,name,category,rate,position) SELECT "
                  "id,name,category,rate,position FROM equipment WHERE contract IS NULL");
            query("UPDATE settings SET snapshot_ready=true");
        });
        return;
    }
    if (action == "add" || action == "edit" || action == "delete")
        requireAdmin(user);
    if (action == "add" || action == "edit") {
        const string id =
            action == "add" ? to_string(number(body.value("inventory", ""))) : unseal(body.value("key", ""));
        const string name = field(body, "name", 120, "Название");
        const string category = field(body, "category", 60, "Категория");
        const string rate = to_string(number(body.value("rate", "")));
        auto changed =
            action == "add"
                ? query("INSERT INTO equipment(id,name,category,rate,changed_by) VALUES($1,$2,$3,$4,$5) "
                        "RETURNING id",
                        {id, name, category, rate, user.login})
                : query("UPDATE equipment SET name=$2,category=$3,rate=$4,changed_by=$5 WHERE id=$1 "
                        "RETURNING id",
                        {id, name, category, rate, user.login});
        if (changed.empty())
            throw HttpError{409, "Карточка уже удалена. Обновите список."};
        return;
    }
    const string id = unseal(body.value("key", ""));
    Rows changed;
    if (action == "issue")
        changed = query("UPDATE equipment SET contract=$2,changed_by=$3 WHERE id=$1 "
                        "AND contract IS NULL RETURNING id",
                        {id, field(body, "contract", 40, "Номер договора"), user.login});
    else if (action == "return")
        changed = query("UPDATE equipment SET contract=NULL,changed_by=$2 WHERE id=$1 "
                        "AND contract IS NOT NULL RETURNING id",
                        {id, user.login});
    else if (action == "delete")
        changed = query("DELETE FROM equipment WHERE id=$1 AND contract IS NULL RETURNING id", {id});
    else
        throw HttpError{422, "Неизвестное действие."};
    if (changed.empty())
        throw HttpError{409, "Действие недоступно для текущего состояния. Обновите список."};
}
} // namespace

int main(int argc, char** argv) {
    const bool audience = argc == 2 && string(argv[1]) == "--audience";
    try {
        if (sodium_init() < 0)
            return 1;
        randombytes_buf(referenceKey.data(), referenceKey.size());
        connectDatabase(!audience);
        query("SET statement_timeout='5s'");
        httplib::Server server;
        server.set_payload_max_length(16384);
        server.set_default_headers(
            {{"Cache-Control", "no-store"},
             {"X-Content-Type-Options", "nosniff"},
             {"Referrer-Policy", "no-referrer"},
             {"Content-Security-Policy", "default-src 'self'; object-src 'none'; "
                                         "base-uri 'none'; frame-ancestors 'none'; form-action 'self'"}});
        if (!server.set_mount_point("/", "/opt/rental/web"))
            throw Error("Нет файлов веб-интерфейса");

        auto handle = [audience](auto action) {
            return [action, audience](const httplib::Request& req, httplib::Response& res) {
                try {
                    const string host = req.get_header_value("Host");
                    const string address = host.substr(0, host.find(':'));
                    if (!audience && address != "127.0.0.1" && address != "localhost")
                        throw HttpError{403, "Откройте рабочее место на ноутбуке."};
                    const lock_guard<mutex> lock(database);
                    if (req.method == "POST" && (req.get_header_value("X-Rental-Request") != "1" ||
                                                 req.get_header_value("Content-Type") != "application/json"))
                        throw HttpError{403, "Запрос отклонён."};
                    action(req, res);
                } catch (const HttpError& e) {
                    json(res, {{"error", e.message}}, e.status);
                } catch (const Json::exception&) {
                    json(res, {{"error", "Проверьте поля формы."}}, 422);
                } catch (const Error& e) {
                    const string message = e.what();
                    if (message == "Номер или логин уже существует")
                        json(res, {{"error", message}}, 409);
                    else
                        json(res, {{"error", "База данных недоступна. Повторите позже."}}, 503);
                }
            };
        };

        server.Get(
            "/api/session", handle([audience](const auto& req, auto& res) {
                if (audience) {
                    json(res, {{"audience", true}});
                    return;
                }
                auto user = currentUser(req);
                const bool setup = query("SELECT initialized FROM settings") == Rows{{"f"}};
                json(res,
                     {{"setup", setup}, {"login", user ? user->login : ""}, {"admin", user && user->admin}});
            }));
        server.Get("/api/catalog", handle([audience](const auto& req, auto& res) {
                       if (!audience && !currentUser(req))
                           throw HttpError{401, "Войдите в систему."};
                       catalog(req, res, audience);
                   }));
        if (!audience) {
            server.Post(
                "/api/login", handle([](const auto& req, auto& res) {
                    const auto body = Json::parse(req.body);
                    const string login = loginName(body);
                    string password = body.value("password", "");
                    if (password.empty() || password.size() > 128)
                        throw HttpError{422, "Проверьте пароль."};
                    if (query("SELECT initialized FROM settings") == Rows{{"f"}}) {
                        const string hash = hashPassword(password);
                        transaction([&] {
                            query("INSERT INTO staff(login,password_hash,is_admin) VALUES($1,$2,true)",
                                  {login, hash});
                            query("UPDATE settings SET initialized=true,registry_ready=true");
                        });
                    } else {
                        auto& previous = attempts[req.remote_addr];
                        const auto now = Clock::now();
                        if (previous != Clock::time_point{} && now - previous < chrono::seconds(1))
                            throw HttpError{429, "Подождите секунду и повторите вход."};
                        previous = now;
                        auto rows =
                            query("SELECT login,password_hash FROM staff ORDER BY (login=$1) DESC LIMIT 1",
                                  {login});
                        const bool verified =
                            !rows.empty() && crypto_pwhash_str_verify(rows.front()[1].c_str(),
                                                                      password.data(), password.size()) == 0;
                        sodium_memzero(password.data(), password.size());
                        if (!verified || rows.front()[0] != login)
                            throw HttpError{401, "Неверный логин или пароль."};
                    }
                    sessions.erase(cookie(req));
                    for (auto it = sessions.begin(); it != sessions.end();) {
                        if (it->second.expires <= Clock::now())
                            it = sessions.erase(it);
                        else
                            ++it;
                    }
                    const string key = token();
                    sessions[key] = {login, Clock::now() + chrono::hours(2)};
                    res.set_header("Set-Cookie", "rental_session=" + key +
                                                     "; HttpOnly; SameSite=Strict; Path=/; Max-Age=7200");
                    json(res, {{"ok", true}});
                }));
            server.Post("/api/logout", handle([](const auto& req, auto& res) {
                            sessions.erase(cookie(req));
                            res.set_header("Set-Cookie",
                                           "rental_session=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0");
                            json(res, {{"ok", true}});
                        }));
            server.Get("/api/staff", handle([](const auto& req, auto& res) {
                           const auto user = currentUser(req);
                           if (!user)
                               throw HttpError{401, "Войдите в систему."};
                           requireAdmin(*user);
                           Json rows = Json::array();
                           for (const auto& row : query("SELECT login,is_admin FROM staff ORDER BY login"))
                               rows.push_back({{"login", row[0]}, {"admin", row[1] == "t"}});
                           json(res, rows);
                       }));
            server.Post(
                "/api/staff", handle([](const auto& req, auto& res) {
                    const auto user = currentUser(req);
                    if (!user)
                        throw HttpError{401, "Войдите в систему."};
                    requireAdmin(*user);
                    const auto data = Json::parse(req.body);
                    const string name = loginName(data);
                    const string role = data.value("admin", false) ? "true" : "false";
                    if (data.value("changeRole", false)) {
                        transaction([&] {
                            query("LOCK TABLE staff IN SHARE ROW EXCLUSIVE MODE");
                            auto changed = query(
                                "UPDATE staff SET is_admin=$2 WHERE login=$1 RETURNING login", {name, role});
                            if (changed.empty())
                                throw HttpError{404, "Пользователь не найден."};
                            if (query("SELECT EXISTS(SELECT FROM staff WHERE is_admin)") != Rows{{"t"}})
                                throw HttpError{409, "Сохраните хотя бы одного администратора."};
                        });
                    } else {
                        string password = data.value("password", "");
                        query("INSERT INTO staff(login,password_hash,is_admin) VALUES($1,$2,$3)",
                              {name, hashPassword(password), role});
                    }
                    json(res, {{"ok", true}});
                }));
            server.Post("/api/change", handle([](const auto& req, auto& res) {
                            const auto user = currentUser(req);
                            if (!user)
                                throw HttpError{401, "Войдите в систему."};
                            const auto data = Json::parse(req.body);
                            change(data, *user);
                            Json result{{"ok", true}};
                            if (data.value("action", "") == "snapshot")
                                result["count"] = query("SELECT count(*) FROM available").front().front();
                            json(res, result);
                        }));
        }
        cout << "Интерфейс запущен на порту 8080" << endl;
        return server.listen("0.0.0.0", 8080) ? 0 : 1;
    } catch (const exception& e) {
        cerr << e.what() << endl;
        return 1;
    }
}
