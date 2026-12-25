#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <libpq-fe.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
using namespace std;

namespace {
void require(bool ok, const string& message) {
    if (!ok)
        throw runtime_error(message);
}

using Connection = unique_ptr<PGconn, decltype(&PQfinish)>;

Connection connect() {
    Connection db(PQconnectdb(""), PQfinish);
    require(db && PQstatus(db.get()) == CONNECTION_OK, "Нет тестового соединения");
    return db;
}

string sql(PGconn* db, const char* q) {
    unique_ptr<PGresult, decltype(&PQclear)> res(PQexec(db, q), PQclear);
    require(res && (PQresultStatus(res.get()) == PGRES_TUPLES_OK ||
                    PQresultStatus(res.get()) == PGRES_COMMAND_OK),
            "Ошибка контрольного запроса");
    return PQntuples(res.get()) ? PQgetvalue(res.get(), 0, 0) : "";
}

using File = unique_ptr<FILE, decltype(&fclose)>;

pid_t launchWithInput(const char* binary, int inFd, FILE* out, const char* tag) {
    pid_t pid = fork();
    require(pid >= 0, "Ошибка fork");
    if (pid == 0) {
        if (dup2(inFd, 0) < 0 || dup2(fileno(out), 1) < 0 || dup2(fileno(out), 2) < 0 ||
            setenv("PGAPPNAME", tag, 1) != 0)
            _exit(126);
        execl(binary, binary, static_cast<char*>(nullptr));
        _exit(127);
    }
    return pid;
}

pid_t launch(const char* binary, const string& input, FILE* out, const char* tag) {
    File in(tmpfile(), fclose);
    require(bool(in), "Временный поток ввода");
    fputs(input.c_str(), in.get());
    rewind(in.get());
    return launchWithInput(binary, fileno(in.get()), out, tag);
}

string run(const char* binary, const string& input, const string& expected) {
    File out(tmpfile(), fclose);
    require(bool(out), "Временный поток вывода");
    pid_t pid = launch(binary, input, out.get(), "rental-check");
    int status = 0;
    require(waitpid(pid, &status, 0) == pid, "Ошибка ожидания");
    rewind(out.get());
    string text;
    char buffer[2048];
    while (fgets(buffer, sizeof(buffer), out.get()))
        text += buffer;
    require(WIFEXITED(status) && WEXITSTATUS(status) == 0 && text.find(expected) != string::npos,
            "Не получен результат: " + expected + "\n" + text);
    return text;
}

// Сравниваем все значения и порядок, включая роли и строки проверки паролей.
string state(PGconn* db) {
    return sql(db, "SELECT jsonb_build_array("
                   "(SELECT jsonb_agg(e ORDER BY position) FROM equipment e),"
                   "(SELECT jsonb_agg(a ORDER BY position) FROM available a),"
                   "(SELECT jsonb_agg(s ORDER BY login) FROM staff s),"
                   "(SELECT to_jsonb(g) FROM settings g))::text");
}

// Возвращаем две исходные карточки, роли и пустой, ещё не созданный снимок.
void resetFixture(PGconn* db) {
    sql(db, "BEGIN");
    sql(db, "DELETE FROM available");
    sql(db, "DELETE FROM equipment");
    sql(db, "INSERT INTO equipment OVERRIDING SYSTEM VALUE SELECT * FROM base_cards");
    sql(db, "UPDATE staff SET is_admin=(login='admin')");
    sql(db, "UPDATE settings SET snapshot_ready=false,registry_ready=true");
    sql(db, "COMMIT");
}

bool waitFor(PGconn* db, const char* condition) {
    for (int attempt = 0; attempt < 400; ++attempt) {
        if (sql(db, condition) == "t")
            return true;
        usleep(25000);
    }
    return false;
}

// Сервер задерживает последнюю команду транзакции реального клиента на строке settings.
void interruptSelection(PGconn* db, const char* binary) {
    File out(tmpfile(), fclose);
    require(bool(out), "Временный поток вывода");
    sql(db, "BEGIN");
    sql(db, "SELECT singleton FROM settings FOR UPDATE");
    pid_t pid = launch(binary, "operator1\ntest-op\nОтобрать\nВыход\n", out.get(), "rental-k14");
    auto observer = connect();
    bool blocked = waitFor(observer.get(), "SELECT EXISTS(SELECT FROM pg_stat_activity "
                                           "WHERE application_name='rental-k14' AND wait_event_type='Lock' "
                                           "AND query LIKE 'UPDATE settings SET snapshot_ready%')");
    kill(pid, SIGKILL);
    int status = 0;
    bool stopped = waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
    sql(db, "ROLLBACK");
    require(blocked && stopped, "Остановка клиента перед COMMIT");
    require(waitFor(db, "SELECT NOT EXISTS(SELECT FROM pg_stat_activity "
                        "WHERE application_name='rental-k14')"),
            "Закрытие сеанса приложения");
}

// После сообщения об успешном сохранении завершаем клиент, пока он ждёт следующую команду.
void interruptAfterCommit(PGconn* db, const char* binary) {
    int channel[2];
    require(pipe(channel) == 0, "Создание канала ввода");
    File out(tmpfile(), fclose);
    require(bool(out), "Поток журнала клиента");
    pid_t pid = launchWithInput(binary, channel[0], out.get(), "rental-k14-commit");
    close(channel[0]);
    const string input = "operator1\ntest-op\nОтобрать\n";
    bool sent = write(channel[1], input.data(), input.size()) == ssize_t(input.size());
    char log[16384];
    bool confirmed = false;
    for (int attempt = 0; sent && !confirmed && attempt < 400; ++attempt) {
        auto n = pread(fileno(out.get()), log, sizeof(log), 0);
        confirmed = n > 0 && string(log, size_t(n)).find("Отбор сохранён. Записей: 1") != string::npos;
        if (!confirmed)
            usleep(25000);
    }
    kill(pid, SIGKILL);
    int status = 0;
    bool stopped = waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
    close(channel[1]);
    require(confirmed && stopped, "Остановка после подтверждённого сохранения");
    require(waitFor(db, "SELECT NOT EXISTS(SELECT FROM pg_stat_activity "
                        "WHERE application_name='rental-k14-commit')"),
            "Закрытие сеанса после COMMIT");
}

void pass(int n, const string& result) {
    cout << "К" << (n < 10 ? "0" : "") << n << " — пройдено. " << result << endl;
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 2 && getenv("RENTAL_TEST_ONLY") && string(getenv("RENTAL_TEST_ONLY")) == "1",
                "Запускайте испытания через scripts/test.sh в отдельной БД");
        auto db = connect();
        require(sql(db.get(), "SELECT NOT initialized AND NOT EXISTS(SELECT FROM staff) FROM settings") ==
                    "t",
                "Нужна новая тестовая БД");
        auto admin = [&](const string& commands, const string& want) {
            return run(argv[1], "admin\ntest-admin\n" + commands + "Выход\n", want);
        };
        auto op = [&](const string& commands, const string& want) {
            return run(argv[1], "operator1\ntest-op\n" + commands + "Выход\n", want);
        };
        run(argv[1],
            "admin\ntest-admin\ntest-admin\nadmin\ntest-admin\nСоздать "
            "пользователя\nоператор\noperator1\ntest-op\ntest-op\nВыход\n",
            "Изменения сохранены");
        require(sql(db.get(), "SELECT count(DISTINCT split_part(password_hash,'$',5)) FROM "
                              "staff WHERE password_hash LIKE '$argon2id$%'") == "2",
                "Соли");
        pass(1, "Первичная настройка, две учётные записи, разные соли Argon2id.");
        run(argv[1], "admin\nошибка\nВыход\n", "Неверный логин или пароль");
        op("", "Роль: оператор");
        pass(2, "Отказ при неверном пароле и вход оператора.");
        admin("Список\n", "Реестр не создан");
        admin("Создать реестр\nСписок\n", "Реестр пуст");
        admin("Добавить\n101\nBosch GBH 2-26 RE\nПерфоратор\n500\nДобавить\n102\nЗУБР "
              "ЗЛ-570Э\nЭлектролобзик\n400\nСоздать реестр\n",
              "Реестр уже существует");
        require(sql(db.get(), "SELECT count(*) FROM equipment") == "2", "Создание реестра");
        pass(3, "Реестр создан один раз, добавлены 101 и 102.");
        sql(db.get(), "CREATE TEMP TABLE base_cards AS SELECT * FROM equipment");
        resetFixture(db.get());
        auto list = admin("Список\n", "Перфоратор | 500 | Свободно");
        require(list.find("Электролобзик | 400 | Свободно") != string::npos, "Список");
        pass(4, "Прочитаны пустой и заполненный реестры.");
        resetFixture(db.get());
        const string baseline = state(db.get());
        admin("Добавить\n103\nПила\nИнструмент\n100\nИзменить\n103\nПила\nИнструмент\n200\nДа"
              "\nУдалить\n103\nНет\n",
              "Операция отменена");
        require(sql(db.get(), "SELECT rate FROM equipment WHERE id=103") == "200", "Тариф");
        admin("Удалить\n103\nДа\n", "Карточка удалена");
        require(state(db.get()) == baseline, "Удаление 103 изменило исходный набор");
        pass(5, "Изменение, отмена и физическое удаление.");
        resetFixture(db.get());
        admin("Найти\n101\n", "Bosch GBH");
        admin("Найти\n999\n", "Оборудование не найдено");
        pass(6, "Точный поиск существующего и отсутствующего номера.");
        string issue = "Выдать\n101\nD-17\nДа\n", back = "Вернуть\n101\nДа\n";
        resetFixture(db.get());
        op(issue + "Отобрать\n", "Отбор сохранён. Записей: 1");
        require(sql(db.get(), "SELECT string_agg(id::text,',') FROM available") == "102", "Отбор");
        op("Выдать\n102\nD-18\nДа\nОтобрать\n", "Отбор сохранён. Записей: 0");
        pass(7, "Снимок содержал 102, затем ноль записей.");
        resetFixture(db.get());
        op(issue + "Отобрать\n" + back, "Возврат сохранён");
        require(op("Открыть отбор\n", "ЗУБР").find("Bosch") == string::npos, "Снимок изменился");
        pass(8, "Снимок сохранён после возврата и нового входа.");
        resetFixture(db.get());
        op(issue, "выдан по договору");
        for (bool desc : {false, true}) {
            auto out =
                op(string("Сортировать\nтариф\n") + (desc ? "по убыванию\n" : "по возрастанию\n"), "Bosch");
            require(out.find("101 | ") == string::npos && out.find("102 | ") == string::npos &&
                        out.find("1 | ") != string::npos && out.find("2 | ") != string::npos,
                    "Нумерация строк");
            require((out.find("Bosch") < out.find("ЗУБР")) == desc, "Сортировка");
        }
        require(op("Фильтр\nВыдано\n", "Bosch").find("ЗУБР") == string::npos, "Фильтр");
        pass(9, "Оба направления сортировки и фильтр выдачи.");
        resetFixture(db.get());
        sql(db.get(), "UPDATE settings SET registry_ready=false");
        admin("Список\n", "Реестр не создан");
        sql(db.get(), "UPDATE settings SET registry_ready=true");
        run(argv[1], "admin\ntest-admin\nИзменить\n101\nX\n", "Категория");
        admin("?\n", "Неизвестная команда");
        admin("Добавить\n101\n", "Номер уже существует");
        admin("Добавить\n103\nX\nY\n0\n", "положительное целое");
        require(setenv("PGOPTIONS", "-c default_transaction_read_only=on", 1) == 0,
                "Настройка сеанса только для чтения");
        auto denied = admin("Удалить\n102\nДа\nНайти\n102\n", "SQLSTATE 25006");
        unsetenv("PGOPTIONS");
        require(denied.find("Электролобзик", denied.find("SQLSTATE 25006")) != string::npos,
                "Продолжение после отказа");
        require(state(db.get()) == baseline, "Изменение данных при ошибке");
        pass(10, "Проверены ввод, отсутствие реестра и отказ записи в сеансе только для чтения.");
        resetFixture(db.get());
        op(issue, "D-17");
        admin("Найти\n101\n", "Выдано | D-17");
        pass(11, "Договор прочитан новым процессом.");
        resetFixture(db.get());
        op(issue, "D-17");
        admin("Выдать\n101\n", "уже выдан");
        admin("Удалить\n101\n", "удалить выданный");
        op(back + "Вернуть\n101\n", "уже свободен");
        require(sql(db.get(), "SELECT contract IS NULL FROM equipment WHERE id=101") == "t", "Возврат");
        pass(12, "Недопустимые переходы отклонены; возврат очистил договор.");
        resetFixture(db.get());
        op(issue, "D-17");
        op(back, "Возврат сохранён");
        const string beforeDenial = state(db.get());
        op("Изменить\n", "Недостаточно прав");
        require(state(db.get()) == beforeDenial, "Изменение данных при отказе в правке");
        op("Назначить роль\n", "Недостаточно прав");
        require(state(db.get()) == beforeDenial, "Изменение данных при отказе в смене роли");
        admin("Назначить роль\nоператор\nadmin\n", "последнего администратора");
        admin("Назначить роль\nадминистратор\noperator1\n", "Изменения сохранены");
        op("Изменить\n101\nBosch GBH 2-26 RE\nПерфоратор\n501\nДа\n", "Изменения сохранены");
        require(sql(db.get(), "SELECT changed_by FROM equipment WHERE id=101") == "operator1",
                "Автор изменения");
        pass(13, "Разграничение прав, смена роли и защита последнего администратора.");
        resetFixture(db.get());
        op("Отобрать\n", "Записей: 2");
        op(issue, "D-17");
        const string beforeCrash = state(db.get());
        interruptSelection(db.get(), argv[1]);
        require(state(db.get()) == beforeCrash, "После прерывания изменилась база");
        op("Открыть отбор\n", "Bosch");
        interruptAfterCommit(db.get(), argv[1]);
        auto fresh = op("Открыть отбор\n", "ЗУБР");
        require(fresh.find("Bosch") == string::npos, "Фиксация снимка");
        pass(14, "Остановка клиента до COMMIT сохранила обе строки снимка; после фиксации остался 102.");
    } catch (const exception& e) {
        cerr << e.what() << '\n';
        return 1;
    }
}
