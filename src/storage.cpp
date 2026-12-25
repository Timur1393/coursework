#include "app.hpp"
#include <libpq-fe.h>
#include <memory>
using namespace std;

namespace rental {
namespace {
unique_ptr<PGconn, decltype(&PQfinish)> connection(nullptr, PQfinish);
}

// Открывает соединение и занимает блокировку единственного рабочего места.
void connectDatabase(bool exclusive) {
    connection.reset(PQconnectdb(""));
    if (!connection || PQstatus(connection.get()) != CONNECTION_OK)
        throw Error("Нет соединения с PostgreSQL. Проверьте параметры PGHOST, PGDATABASE и "
                    "учётные данные.");
    if (PQsetClientEncoding(connection.get(), "UTF8") != 0)
        throw Error("Сервер не поддерживает UTF-8");
    // Блокировка сеанса снимается самим PostgreSQL при отключении клиента.
    if (exclusive && query("SELECT pg_try_advisory_lock(310525)") != Rows{{"t"}})
        throw Error("Рабочая база уже открыта");
}

// Передаёт SQL и значения параметров отдельно, возвращает строки результата.
Rows query(const string& sql, const vector<string>& params) {
    vector<const char*> values;
    for (const auto& p : params)
        values.push_back(p.c_str());
    unique_ptr<PGresult, decltype(&PQclear)> result(PQexecParams(connection.get(), sql.c_str(),
                                                                 static_cast<int>(values.size()), nullptr,
                                                                 values.data(), nullptr, nullptr, 0),
                                                    PQclear);
    if (!result)
        throw Error("Ошибка соединения с PostgreSQL");
    auto status = PQresultStatus(result.get());
    if (status != PGRES_COMMAND_OK && status != PGRES_TUPLES_OK) {
        const char* state = PQresultErrorField(result.get(), PG_DIAG_SQLSTATE);
        if (state && string(state) == "23505")
            throw Error("Номер или логин уже существует");
        throw Error("Ошибка операции PostgreSQL (SQLSTATE " + string(state ? state : "08006") + ")");
    }
    Rows rows;
    for (int i = 0; i < PQntuples(result.get()); ++i) {
        auto& row = rows.emplace_back();
        for (int j = 0; j < PQnfields(result.get()); ++j)
            row.emplace_back(PQgetvalue(result.get(), i, j));
    }
    return rows;
}

// Фиксирует группу операций или отменяет её при исключении.
void transaction(const function<void()>& work) {
    query("BEGIN");
    try {
        work();
        query("COMMIT");
    } catch (...) {
        auto* result = PQexec(connection.get(), "ROLLBACK");
        PQclear(result);
        throw;
    }
}
} // namespace rental
