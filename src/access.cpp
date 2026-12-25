#include "app.hpp"
#include <algorithm>
using namespace std;

namespace rental {
namespace {
const vector<string> common = {
    "Список", "Найти",   "Сортировать",          "Фильтр", "Отобрать", "Открыть отбор",
    "Выдать", "Вернуть", "Сменить пользователя", "Выход"};
const vector<string> admin = {"Создать реестр", "Добавить",       "Изменить",
                              "Удалить",        "Учётные записи", "Создать пользователя",
                              "Назначить роль"};
} // namespace

// Печатает общий список и дополнительные команды администратора.
void showCommands(bool isAdmin) {
    for (auto& cmd : common)
        cout << cmd << "  ";
    if (isAdmin)
        for (auto& cmd : admin)
            cout << cmd << "  ";
    cout << '\n';
}

// Проверяет право текущей роли на введённую команду.
void authorize(const string& cmd, bool isAdmin) {
    if (find(admin.begin(), admin.end(), cmd) != admin.end()) {
        if (!isAdmin)
            throw Error("Недостаточно прав");
    } else if (find(common.begin(), common.end(), cmd) == common.end())
        throw Error("Неизвестная команда. Повторите ввод");
}
} // namespace rental
