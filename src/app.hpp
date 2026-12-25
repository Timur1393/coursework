#pragma once
#include <cstdint>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace rental {
using namespace std;

using Error = runtime_error;

struct End {};

struct Card {
    uint32_t id{}, rate{}; // Инвентарный номер и целый суточный тариф в рублях.
    string name, category, contract;
    bool issued{}; // Определяется наличием действующего договора.
};

struct User {
    string login, hash;
    bool admin{};
};

string prompt(const string& label, bool secret = false, bool cancellable = true);
bool validText(const string&, size_t limit);
string field(const string&, size_t);
uint32_t number(const string&);
string choose(const string&, const string&, const string&, bool cancellable = true);
void confirm(const string&);
using Rows = vector<vector<string>>;
void connectDatabase(bool exclusive = true);
Rows query(const string& sql, const vector<string>& params = {});
void transaction(const function<void()>& work);
vector<User> users();
void insertUser(const User& user);
User createUser(bool admin);

User login();
void manage(const string& command, User& session);
void showCommands(bool isAdmin);
void authorize(const string& cmd, bool isAdmin);
void equipment(const string& command, const User& session);
} // namespace rental
