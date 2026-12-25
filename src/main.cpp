#include "app.hpp"
#include <sodium.h>
using namespace std;
using namespace rental;

// Инициализация базы, вход и диспетчеризация команд текущего сотрудника.
int main() {
    try {
        if (sodium_init() < 0)
            throw Error("Ошибка инициализации libsodium");
        connectDatabase();
        cout << "Учёт проката\n";
        while (query("SELECT initialized FROM settings") == Rows{{"f"}}) {
            if (query("SELECT EXISTS(SELECT FROM staff) OR registry_ready FROM settings") != Rows{{"f"}})
                throw Error("Нарушена целостность базы. Восстановите резервную копию.");
            try {
                cout << "Создайте администратора\n";
                auto admin = createUser(true);
                transaction([&] {
                    insertUser(admin);
                    query("UPDATE settings SET initialized=true");
                });
            } catch (const Error& e) {
                cout << e.what() << '\n';
            }
        }
        if (query("SELECT initialized FROM settings") != Rows{{"t"}})
            throw Error("Требуется восстановление настроек базы");
        users();
        optional<User> session;
        for (;;)
            try {
                if (!session)
                    session = login();
                cout << "Пользователь: " << session->login
                     << ". Роль: " << (session->admin ? "администратор" : "оператор") << "\n";
                showCommands(session->admin);
                auto cmd = prompt("Команда", false, false);
                if (cmd == "Выход")
                    break;
                if (cmd == "Сменить пользователя") {
                    session.reset();
                    continue;
                }
                authorize(cmd, session->admin);
                if (cmd == "Учётные записи" || cmd == "Создать пользователя" || cmd == "Назначить роль") {
                    manage(cmd, *session);
                    cout << "Изменения сохранены\n";
                } else
                    equipment(cmd, *session);
            } catch (const exception& e) {
                cout << e.what() << '\n';
            }

    } catch (const End&) {
        return 0;
    } catch (const exception& e) {
        cerr << e.what() << '\n';
        return 1;
    }
}
