#include "app.hpp"
#include <algorithm>
using namespace std;

namespace rental {
// Преобразует строку PostgreSQL в карточку экземпляра.
static Card card(const vector<string>& r) {
    return {static_cast<uint32_t>(stoul(r[0])),
            static_cast<uint32_t>(stoul(r[3])),
            r[1],
            r[2],
            r[4],
            !r[4].empty()};
}

// Выводит одну карточку с состоянием и номером договора.
static void show(const Card& c, size_t row = 0) {
    if (row)
        cout << row << " | ";
    cout << c.name << " | " << c.category << " | " << c.rate << " | " << (c.issued ? "Выдано" : "Свободно")
         << " | " << (c.issued ? c.contract : "—") << '\n';
}

// Читает список или снимок, применяет фильтр и выбранный порядок вывода.
static void display(const string& cmd) {
    bool selected = cmd == "Открыть отбор";
    string status;
    if (cmd == "Фильтр")
        status = choose("Состояние", "Свободно", "Выдано");
    vector<Card> sorted;
    bool sortRequested = cmd == "Сортировать", byRate = false, descending = false;
    if (sortRequested) {
        byRate = choose("Поле", "номер", "тариф") == "тариф";
        descending = choose("Порядок", "по возрастанию", "по убыванию") == "по убыванию";
    }
    size_t count = 0;
    cout << "Строка | Название | Категория | ₽/сут | Состояние | Договор\n";
    if (selected && query("SELECT snapshot_ready FROM settings") != Rows{{"t"}})
        throw Error("Сначала выполните отбор");
    string sql = selected ? "SELECT id,name,category,rate,'' FROM available"
                          : "SELECT id,name,category,rate,contract FROM equipment";
    if (!status.empty())
        sql += status == "Выдано" ? " WHERE contract IS NOT NULL" : " WHERE contract IS NULL";
    for (const auto& row : query(sql + " ORDER BY position")) {
        ++count;
        if (sortRequested)
            sorted.push_back(card(row));
        else
            show(card(row), count);
    }
    // Для одинакового тарифа номер всегда упорядочивается по возрастанию.
    if (sortRequested) {
        sort(sorted.begin(), sorted.end(), [&](auto& a, auto& b) {
            if (byRate && a.rate == b.rate)
                return a.id < b.id;
            auto x = byRate ? a.rate : a.id, y = byRate ? b.rate : b.id;
            return descending ? x > y : x < y;
        });
        for (size_t i = 0; i < sorted.size(); ++i)
            show(sorted[i], i + 1);
    }
    if (!count)
        cout << (selected         ? "В отборе нет записей"
                 : status.empty() ? "Реестр пуст"
                                  : "Совпадений нет")
             << '\n';
}

// Выполняет команду реестра от имени вошедшего сотрудника.
void equipment(const string& cmd, const User& session) {
    if (cmd == "Создать реестр") {
        if (query("UPDATE settings SET registry_ready=true WHERE NOT registry_ready "
                  "RETURNING singleton")
                .empty())
            throw Error("Реестр уже существует");
        cout << "Реестр создан\n";
        return;
    }
    if (query("SELECT registry_ready FROM settings") != Rows{{"t"}})
        throw Error("Реестр не создан");
    if (cmd == "Отобрать") {
        size_t count = 0;
        transaction([&] {
            query("DELETE FROM available");
            query("INSERT INTO available(id,name,category,rate,position) "
                  "SELECT id,name,category,rate,position FROM equipment WHERE contract IS "
                  "NULL");
            query("UPDATE settings SET snapshot_ready=true");
            count = stoul(query("SELECT count(*) FROM available").at(0).at(0));
        });
        cout << "Отбор сохранён. Записей: " << count << '\n';
        return;
    }
    if (cmd == "Список" || cmd == "Открыть отбор" || cmd == "Фильтр" || cmd == "Сортировать") {
        display(cmd);
        return;
    }
    uint32_t id = number("Инвентарный номер");
    optional<Card> old;
    const auto key = to_string(id);
    auto match = query("SELECT id,name,category,rate,contract FROM equipment WHERE id=$1", {key});
    if (!match.empty())
        old = card(match.front());
    if (cmd == "Добавить" && old)
        throw Error("Номер уже существует");
    if (cmd != "Добавить" && !old)
        throw Error("Оборудование не найдено");
    Card c = old.value_or(Card{});
    c.id = id;
    if (old)
        show(c);
    if (cmd == "Найти")
        return;
    if (cmd == "Добавить" || cmd == "Изменить") {
        c.name = field("Название", 120);
        c.category = field("Категория", 60);
        c.rate = number("Тариф, рублей за сутки");
    } else if (cmd == "Выдать") {
        if (c.issued)
            throw Error("Экземпляр уже выдан");
        c.contract = field("Номер договора", 40);
        c.issued = true;
    } else if (cmd == "Вернуть") {
        if (!c.issued)
            throw Error("Экземпляр уже свободен");
        c.contract.clear();
        c.issued = false;
    } else if (cmd == "Удалить" && c.issued)
        throw Error("Нельзя удалить выданный экземпляр");
    if (old)
        confirm(cmd + " экземпляр " + old->name + "?");
    Rows changed;
    if (cmd == "Добавить")
        changed = query("INSERT INTO equipment(id,name,category,rate,changed_by) "
                        "VALUES($1,$2,$3,$4,$5) RETURNING id",
                        {key, c.name, c.category, to_string(c.rate), session.login});
    else if (cmd == "Изменить")
        changed = query("UPDATE equipment SET name=$2,category=$3,rate=$4,changed_by=$5 "
                        "WHERE id=$1 RETURNING id",
                        {key, c.name, c.category, to_string(c.rate), session.login});
    else if (cmd == "Удалить")
        changed = query("DELETE FROM equipment WHERE id=$1 AND contract IS NULL RETURNING id", {key});
    else if (cmd == "Выдать")
        changed = query("UPDATE equipment SET contract=$2,changed_by=$3 WHERE id=$1 AND "
                        "contract IS NULL RETURNING id",
                        {key, c.contract, session.login});
    else if (cmd == "Вернуть")
        changed = query("UPDATE equipment SET contract=NULL,changed_by=$3 WHERE id=$1 AND "
                        "contract=$2 RETURNING id",
                        {key, old->contract, session.login});
    if (changed.empty())
        throw Error("Карточка изменилась. Повторите операцию");
    if (cmd == "Выдать")
        cout << "Экземпляр выдан по договору " << c.contract;
    else if (cmd == "Вернуть")
        cout << "Возврат сохранён. Экземпляр свободен";
    else
        cout << (cmd == "Добавить"  ? "Карточка добавлена"
                 : cmd == "Удалить" ? "Карточка удалена"
                                    : "Изменения сохранены");
    cout << '\n';
}
} // namespace rental
