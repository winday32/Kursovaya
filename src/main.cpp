#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <openssl/sha.h>     // Для хэширования паролей
#include <libpq-fe.h>        // Клиент PostgreSQL

#include "../external/httplib.h"  // HTTP-сервер
#include <nlohmann/json.hpp>      // Работа с JSON

using json = nlohmann::json;

// Конфигурация сервера
struct Config {
    std::string db_host = "localhost";
    std::string db_port = "5432";
    std::string db_name = "autosalon_db";
    std::string db_user = "autosalon";
    std::string db_password = "autosalon_pass";
    int http_port = 8080;
};

// Загрузка конфигурации из переменных окружения
Config load_config() {
    Config cfg;
    if (const char* v = std::getenv("DB_HOST")) cfg.db_host = v;
    if (const char* v = std::getenv("DB_PORT")) cfg.db_port = v;
    if (const char* v = std::getenv("DB_NAME")) cfg.db_name = v;
    if (const char* v = std::getenv("DB_USER")) cfg.db_user = v;
    if (const char* v = std::getenv("DB_PASSWORD")) cfg.db_password = v;
    if (const char* v = std::getenv("HTTP_PORT")) cfg.http_port = std::stoi(v);
    return cfg;
}

// Формирование строки подключения к PostgreSQL
std::string build_conninfo(const Config& cfg) {
    return "host=" + cfg.db_host +
           " port=" + cfg.db_port +
           " dbname=" + cfg.db_name +
           " user=" + cfg.db_user +
           " password=" + cfg.db_password;
}

// Хэширование строки по алгоритму SHA256
std::string sha256_hex(const std::string& data) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(data.c_str()), data.size(), hash);
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (int i = 0; i < SHA256_DIGEST_LENGTH; ++i) {
        out.push_back(hex[(hash[i] >> 4) & 0xF]);
        out.push_back(hex[hash[i] & 0xF]);
    }
    return out;
}

// Генерация случайной hex-строки (для сессий и salt)
std::string random_hex(size_t bytes_len = 16) {
    std::random_device rd;
    std::mt19937 rng(rd());
    std::uniform_int_distribution<int> dist(0, 255);
    std::string out;
    out.reserve(bytes_len * 2);
    static const char* hex = "0123456789abcdef";
    for (size_t i = 0; i < bytes_len; ++i) {
        int v = dist(rng);
        out.push_back(hex[(v >> 4) & 0xF]);
        out.push_back(hex[v & 0xF]);
    }
    return out;
}

// Хэширование пароля с солью
std::string hash_password(const std::string& password, const std::string& salt_hex) {
    return sha256_hex(salt_hex + password);
}

// Проверка пароля (сравнение с хранимым хэшем формата "salt:hash")
bool verify_password(const std::string& stored, const std::string& password) {
    auto pos = stored.find(':');
    if (pos == std::string::npos) return false;
    std::string salt = stored.substr(0, pos);
    std::string expected = stored.substr(pos + 1);
    return hash_password(password, salt) == expected;
}

// Информация о сессии пользователя
struct SessionInfo {
    int user_id;
    std::string role;
    std::chrono::steady_clock::time_point created_at;
};

// Хранилище сессий в памяти сервера
class SessionStore {
public:
    // Создание новой сессии
    std::string create_session(int user_id, const std::string& role) {
        std::lock_guard<std::mutex> lock(mu_);
        std::string token = random_hex(24); // 48 символов
        sessions_[token] = SessionInfo{user_id, role, std::chrono::steady_clock::now()};
        return token;
    }

    // Получение сессии по токену
    std::optional<SessionInfo> get(const std::string& token) {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = sessions_.find(token);
        if (it == sessions_.end()) return std::nullopt; // Сессия не найдена
        return it->second;
    }

    // Удаление сессии (при выходе)
    void remove(const std::string& token) {
        std::lock_guard<std::mutex> lock(mu_);
        sessions_.erase(token);
    }

private:
    std::unordered_map<std::string, SessionInfo> sessions_;
    std::mutex mu_; // Для потокобезопасности
};

// Безопасное выполнение SQL-запроса с параметрами
PGresult* exec_params(PGconn* conn, const std::string& query,
                     const std::vector<std::string>& params) {
    std::vector<const char*> values;
    std::vector<int> lengths;
    std::vector<int> formats;
    values.reserve(params.size());
    lengths.reserve(params.size());
    formats.reserve(params.size());
    for (const auto& p : params) {
        values.push_back(p.c_str());
        lengths.push_back(static_cast<int>(p.size()));
        formats.push_back(0);
    }
    // PQexecParams автоматически экранирует параметры (защита от SQL-инъекций)
    PGresult* res = PQexecParams(conn, query.c_str(),
                                 static_cast<int>(params.size()),
                                 nullptr, values.data(), lengths.data(),
                                 formats.data(), 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK && PQresultStatus(res) != PGRES_COMMAND_OK) {
        std::string err = PQerrorMessage(conn);
        PQclear(res);
        throw std::runtime_error("DB error: " + err);
    }
    return res;
}

// Структура данных пользователя
struct UserRecord {
    int id;
    std::string login;
    std::string password_hash;
    std::string role;
};

// Поиск пользователя по логину
std::optional<UserRecord> find_user(PGconn* conn, const std::string& login) {
    const char* query = "SELECT id, login, password_hash, role FROM users WHERE login = $1";
    PGresult* res = exec_params(conn, query, {login});
    int rows = PQntuples(res);
    if (rows == 0) {
        PQclear(res);
        return std::nullopt; // Пользователь не найден
    }
    UserRecord u;
    u.id = std::stoi(PQgetvalue(res, 0, 0));
    u.login = PQgetvalue(res, 0, 1);
    u.password_hash = PQgetvalue(res, 0, 2);
    u.role = PQgetvalue(res, 0, 3);
    PQclear(res);
    return u;
}

// Конвертация строки результата SQL в JSON
json car_row_to_json(PGresult* res, int row) {
    json obj;
    obj["id"] = std::stoi(PQgetvalue(res, row, 0));
    obj["name"] = PQgetvalue(res, row, 1);
    obj["brand"] = PQgetvalue(res, row, 2);
    obj["model"] = PQgetvalue(res, row, 3);
    obj["country"] = PQgetvalue(res, row, 4);
    obj["year"] = std::stoi(PQgetvalue(res, row, 5));
    obj["price"] = std::stod(PQgetvalue(res, row, 6));
    obj["vin"] = PQgetvalue(res, row, 7);
    obj["available"] = std::string(PQgetvalue(res, row, 8)) == "t"; // PostgreSQL bool → "t"/"f"
    return obj;
}

// Извлечение токена сессии из куки запроса
std::string extract_session_token(const httplib::Request& req) {
    auto it = req.cookies.find("session");
    if (it != req.cookies.end()) {
        return it->second;
    }
    return "";
}

// Вспомогательная функция для отправки JSON ответов
void send_json(httplib::Response& res, int status, const json& body) {
    res.status = status;
    res.set_header("Content-Type", "application/json; charset=utf-8");
    res.set_content(body.dump(), "application/json");
}

int main() {
    // 1. Загрузка конфигурации
    Config cfg = load_config();
    std::cout << "Starting server on port " << cfg.http_port << "...\n";

    // 2. Инициализация компонентов
    SessionStore sessions; // Хранилище сессий
    std::string conninfo = build_conninfo(cfg); // Строка подключения к БД

    // 3. Создание HTTP-сервера
    httplib::Server server;

    // Раздача статических файлов (frontend)
    server.set_mount_point("/", "./public");

    // 4.1 Эндпоинт для входа в систему
    server.Post("/api/login", [&](const httplib::Request& req, httplib::Response& res) {
        try {
            auto body = json::parse(req.body);
            std::string login = body.value("login", "");
            std::string password = body.value("password", "");
            
            // Базовая валидация
            if (login.size() < 3 || password.size() < 3) {
                return send_json(res, 400, {{"error", "Неверные данные"}});
            }
            
            // Подключение к БД
            PGconn* conn = PQconnectdb(conninfo.c_str());
            if (PQstatus(conn) != CONNECTION_OK) {
                PQfinish(conn);
                return send_json(res, 500, {{"error", "Нет соединения с БД"}});
            }
            
            // Поиск пользователя и проверка пароля
            auto user = find_user(conn, login);
            PQfinish(conn);
            if (!user || !verify_password(user->password_hash, password)) {
                return send_json(res, 401, {{"error", "Неверный логин или пароль"}});
            }
            
            // Создание сессии и установка куки
            std::string token = sessions.create_session(user->id, user->role);
            std::string cookie = "session=" + token + "; HttpOnly; Path=/; SameSite=Lax";
            res.set_header("Set-Cookie", cookie);
            return send_json(res, 200, {{"ok", true}, {"role", user->role}});
            
        } catch (const std::exception& ex) {
            return send_json(res, 400, {{"error", "Некорректный JSON"}});
        }
    });

    // 4.2 Эндпоинт для выхода из системы
    server.Post("/api/logout", [&](const httplib::Request& req, httplib::Response& res) {
        std::string token = extract_session_token(req);
        if (!token.empty()) sessions.remove(token);
        res.set_header("Set-Cookie", "session=deleted; Max-Age=0; Path=/; HttpOnly; SameSite=Lax");
        return send_json(res, 200, {{"ok", true}});
    });

    // Middleware для проверки авторизации
    auto require_auth = [&](const httplib::Request& req, httplib::Response& res) -> std::optional<SessionInfo> {
        std::string token = extract_session_token(req);
        if (token.empty()) {
            send_json(res, 401, {{"error", "Не авторизован"}});
            return std::nullopt;
        }
        auto s = sessions.get(token);
        if (!s) {
            send_json(res, 401, {{"error", "Сессия недействительна"}});
            return std::nullopt;
        }
        return s;
    };

    // 4.3 Получение списка автомобилей с фильтрацией
    server.Get("/api/cars", [&](const httplib::Request& req, httplib::Response& res) {
        auto s = require_auth(req, res);
        if (!s) return;

        // Динамическое построение SQL-запроса на основе фильтров
        std::vector<std::string> clauses;
        std::vector<std::string> params;

        // Добавляем фильтры если они указаны
        if (req.has_param("country")) {
            clauses.push_back("country ILIKE $" + std::to_string(params.size() + 1));
            params.push_back("%" + req.get_param_value("country") + "%");
        }
        if (req.has_param("brand")) {
            clauses.push_back("brand ILIKE $" + std::to_string(params.size() + 1));
            params.push_back("%" + req.get_param_value("brand") + "%");
        }
        if (req.has_param("year_from")) {
            clauses.push_back("year >= $" + std::to_string(params.size() + 1));
            params.push_back(req.get_param_value("year_from"));
        }
        if (req.has_param("year_to")) {
            clauses.push_back("year <= $" + std::to_string(params.size() + 1));
            params.push_back(req.get_param_value("year_to"));
        }
        if (req.has_param("available")) {
            clauses.push_back("available = $" + std::to_string(params.size() + 1));
            std::string v = req.get_param_value("available");
            params.push_back((v == "true" || v == "1") ? "true" : "false");
        }

        // Сборка финального SQL-запроса
        std::string query = "SELECT id, name, brand, model, country, year, price, vin, available FROM cars";
        if (!clauses.empty()) {
            query += " WHERE " + clauses[0];
            for (size_t i = 1; i < clauses.size(); ++i) {
                query += " AND " + clauses[i];
            }
        }

        // Выполнение запроса
        PGconn* conn = PQconnectdb(conninfo.c_str());
        if (PQstatus(conn) != CONNECTION_OK) {
            PQfinish(conn);
            return send_json(res, 500, {{"error", "Нет соединения с БД"}});
        }
        PGresult* dbres = exec_params(conn, query, params);
        
        // Конвертация результатов в JSON
        int rows = PQntuples(dbres);
        json arr = json::array();
        for (int i = 0; i < rows; ++i) {
            arr.push_back(car_row_to_json(dbres, i));
        }
        PQclear(dbres);
        PQfinish(conn);
        return send_json(res, 200, arr);
    });

    // 4.4 Получение одного автомобиля по ID
    server.Get(R"(/api/cars/(\d+))", [&](const httplib::Request& req, httplib::Response& res) {
        auto s = require_auth(req, res);
        if (!s) return;
        int car_id = std::stoi(req.matches[1]); // Извлекаем ID из URL

        PGconn* conn = PQconnectdb(conninfo.c_str());
        if (PQstatus(conn) != CONNECTION_OK) {
            PQfinish(conn);
            return send_json(res, 500, {{"error", "Нет соединения с БД"}});
        }
        PGresult* dbres = exec_params(conn,
            "SELECT id, name, brand, model, country, year, price, vin, available FROM cars WHERE id = $1",
            {std::to_string(car_id)});
        if (PQntuples(dbres) == 0) {
            PQclear(dbres);
            PQfinish(conn);
            return send_json(res, 404, {{"error", "Автомобиль не найден"}});
        }
        json obj = car_row_to_json(dbres, 0);
        PQclear(dbres);
        PQfinish(conn);
        return send_json(res, 200, obj);
    });

    // Общая функция для создания/обновления автомобиля
    auto upsert_car = [&](const httplib::Request& req, httplib::Response& res, bool is_create, int car_id = 0) {
        auto s = require_auth(req, res);
        if (!s) return;
        
        // Проверка прав доступа
        if (s->role != "admin" && s->role != "lead") {
            return send_json(res, 403, {{"error", "Недостаточно прав"}});
        }
        
        // Парсинг JSON тела запроса
        json body;
        try {
            body = json::parse(req.body);
        } catch (...) {
            return send_json(res, 400, {{"error", "Некорректный JSON"}});
        }
        
        // Валидация обязательных полей
        auto required = {"name","brand","model","country","vin"};
        for (auto key : required) {
            if (!body.contains(key) || body[key].get<std::string>().empty()) {
                return send_json(res, 400, {{"error", "Поля не заполнены"}});
            }
        }
        
        // Валидация числовых полей
        int year = body.value("year", 0);
        double price = body.value("price", -1.0);
        if (year < 1900 || year > 2100 || price < 0) {
            return send_json(res, 400, {{"error", "Некорректные значения года или цены"}});
        }
        bool available = body.value("available", true);

        // Подключение к БД
        PGconn* conn = PQconnectdb(conninfo.c_str());
        if (PQstatus(conn) != CONNECTION_OK) {
            PQfinish(conn);
            return send_json(res, 500, {{"error", "Нет соединения с БД"}});
        }

        try {
            if (is_create) {
                // Создание нового автомобиля
                exec_params(conn,
                    "INSERT INTO cars (name, brand, model, country, year, price, vin, available) "
                    "VALUES ($1,$2,$3,$4,$5,$6,$7,$8)",
                    {
                        body["name"].get<std::string>(),
                        body["brand"].get<std::string>(),
                        body["model"].get<std::string>(),
                        body["country"].get<std::string>(),
                        std::to_string(year),
                        std::to_string(price),
                        body["vin"].get<std::string>(),
                        available ? "true" : "false"
                    });
                PQfinish(conn);
                return send_json(res, 201, {{"ok", true}}); // 201 Created
            } else {
                // Обновление существующего автомобиля
                exec_params(conn,
                    "UPDATE cars SET name=$1, brand=$2, model=$3, country=$4, year=$5, price=$6, vin=$7, available=$8 "
                    "WHERE id=$9",
                    {
                        body["name"].get<std::string>(),
                        body["brand"].get<std::string>(),
                        body["model"].get<std::string>(),
                        body["country"].get<std::string>(),
                        std::to_string(year),
                        std::to_string(price),
                        body["vin"].get<std::string>(),
                        available ? "true" : "false",
                        std::to_string(car_id)
                    });
                PQfinish(conn);
                return send_json(res, 200, {{"ok", true}});
            }
        } catch (const std::exception& ex) {
            PQfinish(conn);
            std::string err = ex.what();
            // Обработка нарушения уникальности VIN
            if (err.find("duplicate key") != std::string::npos) {
                return send_json(res, 409, {{"error", "VIN должен быть уникальным"}});
            }
            return send_json(res, 500, {{"error", "Ошибка БД"}});
        }
    };

    // 4.5 Создание нового автомобиля
    server.Post("/api/cars", [&](const httplib::Request& req, httplib::Response& res) {
        upsert_car(req, res, true);
    });

    // 4.6 Обновление автомобиля
    server.Put(R"(/api/cars/(\d+))", [&](const httplib::Request& req, httplib::Response& res) {
        int car_id = std::stoi(req.matches[1]);
        upsert_car(req, res, false, car_id);
    });

    // 4.7 Удаление автомобиля
    server.Delete(R"(/api/cars/(\d+))", [&](const httplib::Request& req, httplib::Response& res) {
        auto s = require_auth(req, res);
        if (!s) return;
        if (s->role != "admin" && s->role != "lead") {
            return send_json(res, 403, {{"error", "Недостаточно прав"}});
        }
        int car_id = std::stoi(req.matches[1]);
        PGconn* conn = PQconnectdb(conninfo.c_str());
        if (PQstatus(conn) != CONNECTION_OK) {
            PQfinish(conn);
            return send_json(res, 500, {{"error", "Нет соединения с БД"}});
        }
        exec_params(conn, "DELETE FROM cars WHERE id = $1", {std::to_string(car_id)});
        PQfinish(conn);
        return send_json(res, 200, {{"ok", true}});
    });

    // 5. Health check эндпоинт
    server.Get("/api/health", [&](const httplib::Request&, httplib::Response& res) {
        send_json(res, 200, {{"status", "ok"}});
    });

    // 6. Запуск сервера
    server.listen("0.0.0.0", cfg.http_port);
    return 0;
}
