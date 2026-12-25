"use strict";
const byId = id => document.getElementById(id);
const modal = byId("modal");
const filters = byId("filters");
let session = {};
let view = "current";
let page = 1;
let applied = new URLSearchParams();
let modalAction;
let loading = 0;

async function request(path, data) {
    const options = data === undefined ? {} : {
        method: "POST",
        headers: {"Content-Type": "application/json", "X-Rental-Request": "1"},
        body: JSON.stringify(data)
    };
    const response = await fetch(path, options).catch(() => {
        throw new Error("Связь с программой потеряна. Обновите страницу и проверьте результат операции.");
    });
    const result = await response.json().catch(() => ({}));
    if (!response.ok)
        throw new Error(result.error || "Действие сейчас недоступно.");
    return result;
}

function notice(message, error = false) {
    const element = byId("notice");
    element.textContent = message;
    element.hidden = !message;
    element.classList.toggle("error", error);
}

function button(label, run) {
    const element = document.createElement("button");
    element.className = "secondary";
    element.type = "button";
    element.textContent = label;
    element.addEventListener("click", run);
    return element;
}

function openModal(title, info, fields, onSubmit) {
    byId("modal-title").textContent = title;
    byId("modal-info").textContent = info;
    byId("modal-error").hidden = true;
    const container = byId("fields");
    container.replaceChildren();
    for (const [name, label, value, type] of fields) {
        const wrapper = document.createElement("label");
        wrapper.textContent = label;
        const input = document.createElement(type === "role" ? "select" : "input");
        input.name = name;
        input.required = true;
        if (type === "role") {
            input.append(new Option("Оператор", "false"), new Option("Администратор", "true"));
        } else {
            input.type = type || "text";
            if (type === "number") {
                input.min = "1";
                input.max = "4294967295";
            }
        }
        input.value = value;
        wrapper.append(input);
        container.append(wrapper);
    }
    modalAction = onSubmit;
    modal.showModal();
}

function cardForm(card) {
    const fields = [
        ["name", "Название", card?.name || ""],
        ["category", "Категория", card?.category || ""],
        ["rate", "Тариф в рублях за сутки", card?.rate || "", "number"]
    ];
    if (!card)
        fields.unshift(["inventory", "Инвентарная метка", "", "number"]);
    openModal(card ? "Изменить карточку" : "Добавить карточку", "", fields, async data =>
        change({...data, action: card ? "edit" : "add", key: card?.key}));
}

function operation(card, action) {
    const title = {issue: "Выдать оборудование", return: "Вернуть оборудование", delete: "Удалить карточку"}[action];
    openModal(title, card.contract ? card.name + " · Договор " + card.contract : card.name, action === "issue" ? [["contract", "Номер договора", ""]] : [],
        async data => change({...data, action, key: card.key}));
}

async function change(data) {
    const result = await request("/api/change", data);
    await refresh();
    notice(data.action === "snapshot" ? "Отбор сохранён. Количество карточек — " + result.count + "." : "Изменения сохранены.");
}

function drawRows(result) {
    const target = byId("rows");
    target.replaceChildren();
    const editable = !session.audience && view === "current";
    byId("empty").hidden = result.items.length > 0;
    byId("column-actions").hidden = !editable;
    const labels = ["Номер строки", "Оборудование", "Категория", "Тариф за сутки", "Состояние"];
    for (const card of result.items) {
        const tr = target.insertRow();
        [card.row, card.name, card.category, card.rate.toLocaleString("ru-RU"), card.state].forEach((value, i) => {
            const td = tr.insertCell();
            td.dataset.label = labels[i];
            if (i === 4) {
                const state = document.createElement("span");
                state.className = card.state === "Выдано" ? "badge issued" : "badge";
                state.textContent = value;
                td.append(state);
                if (card.contract) {
                    const contract = document.createElement("small");
                    contract.className = "contract";
                    contract.textContent = "Договор " + card.contract;
                    td.append(contract);
                }
            } else {
                td.textContent = value;
            }
        });
        if (editable) {
            const td = tr.insertCell();
            const actions = document.createElement("div");
            actions.className = "actions";
            const issued = card.state === "Выдано";
            actions.append(button(issued ? "Вернуть" : "Выдать", () => operation(card, issued ? "return" : "issue")));
            if (session.admin) {
                actions.append(button("Изменить", () => cardForm(card)));
                if (!issued)
                    actions.append(button("Удалить", () => operation(card, "delete")));
            }
            td.append(actions);
        }
    }
    byId("page").textContent = "Страница " + result.page;
    byId("previous").disabled = page <= 1;
    byId("next").disabled = !result.more;
}
function staffForm(account) {
    const fields = account ? [["admin", "Роль", String(account.admin), "role"]] :
        [["login", "Логин", ""], ["password", "Пароль", "", "password"], ["admin", "Роль", "false", "role"]];
    openModal(account ? "Изменить роль" : "Добавить сотрудника", account?.login || "", fields, async data => {
        await request("/api/staff", {...data, login: account?.login || data.login,
            admin: data.admin === "true", changeRole: Boolean(account)});
        await init();
        notice("Учётная запись сохранена.");
    });
}

async function refresh() {
    const generation = ++loading;
    if (view === "staff") {
        const staff = await request("/api/staff");
        if (generation !== loading) return;
        const list = byId("staff-list");
        list.replaceChildren();
        for (const account of staff) {
            const row = document.createElement("li");
            const text = document.createElement("span");
            text.textContent = account.login + " — " + (account.admin ? "администратор" : "оператор");
            row.append(text, button("Изменить роль", () => staffForm(account)));
            list.append(row);
        }
        return;
    }
    const query = new URLSearchParams(applied);
    query.set("view", view);
    for (const format of ["csv", "json"]) {
        const exportParams = new URLSearchParams(query);
        exportParams.set("export", format);
        byId(format).href = "/api/catalog?" + exportParams;
    }
    query.set("page", page);
    const result = await request("/api/catalog?" + query);
    if (generation !== loading) return;
    if (page > 1 && !result.items.length) {
        page = 1;
        return refresh();
    }
    drawRows(result);
}

async function select(selected) {
    view = selected === "staff" && !session.admin ? "current" : selected;
    page = 1;
    filters.reset();
    applied = new URLSearchParams();
    byId("catalog").hidden = view === "staff";
    byId("staff").hidden = view !== "staff";
    byId("heading").textContent = view === "saved" ? "Сохранённый отбор" : "Реестр оборудования";
    byId("description").textContent = view === "saved"
        ? "Свободные экземпляры на момент последнего сохранения."
        : "Поиск, фильтрация и просмотр текущего состояния.";
    byId("add").hidden = !session.admin || view !== "current";
    byId("snapshot").hidden = session.audience || view !== "current";
    for (const tab of byId("tabs").querySelectorAll("button")) {
        if (tab.dataset.tab === view) tab.setAttribute("aria-current", "page");
        else tab.removeAttribute("aria-current");
    }
    await refresh();
}

async function init() {
    session = await request("/api/session");
    const visible = Boolean(session.audience || session.login);
    byId("login").hidden = visible;
    byId("workspace").hidden = !visible;
    byId("logout").hidden = !session.login;
    byId("role").textContent = session.audience ? "Демонстрационный просмотр" :
        session.login ? session.login + " — " + (session.admin ? "администратор" : "оператор") : "";
    byId("login-title").textContent = session.setup ? "Создание администратора" : "Вход в систему";
    byId("login-info").textContent = session.setup ? "Для начала работы задайте логин и пароль от 8 байт." : "";
    byId("tabs").querySelector('[data-tab="staff"]').hidden = !session.admin;
    const sort = filters.elements.sort;
    if (session.login && !sort.querySelector('[value="tag"]')) {
        sort.add(new Option("Метка ↑", "tag"));
        sort.add(new Option("Метка ↓", "tagDesc"));
        filters.elements.q.placeholder = "Название, категория или #метка";
    }
    if (visible) await select(view);
}

function bind(id, event, action) {
    byId(id).addEventListener(event, async e => {
        try {
            await action(e);
        } catch (error) {
            notice(error.message, true);
        }
    });
}

bind("login-form", "submit", async e => {
    e.preventDefault();
    await request("/api/login", Object.fromEntries(new FormData(e.target)));
    e.target.reset();
    notice("");
    await init();
});
bind("logout", "click", async () => { await request("/api/logout", {}); notice(""); await init(); });
bind("tabs", "click", async e => { if (e.target.dataset.tab) { notice(""); await select(e.target.dataset.tab); } });
bind("filters", "submit", async e => {
    e.preventDefault();
    page = 1;
    applied = new URLSearchParams(new FormData(filters));
    notice("");
    await refresh();
});
bind("previous", "click", async () => { --page; await refresh(); });
bind("next", "click", async () => { ++page; await refresh(); });
bind("add", "click", () => cardForm());
bind("snapshot", "click", async () => change({action: "snapshot"}));
bind("add-staff", "click", () => staffForm());
bind("cancel", "click", () => modal.close());
bind("edit-form", "submit", async e => {
    e.preventDefault();
    const submit = e.target.querySelector('button:not([type])');
    submit.disabled = true;
    try {
        await modalAction(Object.fromEntries(new FormData(e.target)));
        modal.close();
    } catch (error) {
        const message = byId("modal-error");
        message.textContent = error.message;
        message.hidden = false;
    } finally {
        submit.disabled = false;
    }
});
init().catch(error => notice(error.message, true));
// Показываем ошибку экспорта в интерфейсе, сохраняя текущий отбор.
for (const format of ["csv", "json"]) {
    bind(format, "click", async event => {
        event.preventDefault();
        const response = await fetch(byId(format).href).catch(() => {
            throw new Error("Не удалось скачать файл. Проверьте подключение.");
        });
        if (!response.ok) {
            const result = await response.json().catch(() => ({}));
            throw new Error(result.error || "Выгрузка недоступна.");
        }
        const url = URL.createObjectURL(await response.blob());
        const link = document.createElement("a");
        link.href = url;
        link.download = "equipment." + format;
        link.click();
        setTimeout(() => URL.revokeObjectURL(url), 30000);
        notice("");
    });
}
