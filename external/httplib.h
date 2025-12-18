/*
 * Упрощённая HTTP-библиотека для C++ (cpp-httplib)
 * Версия для базового HTTP-сервера (без SSL)
 */

#pragma once
#define CPPHTTPLIB_VERSION "0.14.1"

#ifndef _WIN32
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace httplib {

// Вспомогательные функции
namespace detail {
inline int close_socket(int sock) {
#ifndef _WIN32
  return close(sock);
#else
  return closesocket(sock);
#endif
}

// Проверка, является ли символ hex-цифрой (0-9, A-F, a-f)
inline bool is_hex(char c) {
  return ('0' <= c && c <= '9') || ('A' <= c && c <= 'F') ||
         ('a' <= c && c <= 'f');
}

// Конвертация hex-символа в число
inline unsigned char from_hex(char c) {
  if ('0' <= c && c <= '9') return c - '0';
  if ('A' <= c && c <= 'F') return c - 'A' + 10;
  if ('a' <= c && c <= 'f') return c - 'a' + 10;
  return 0;
}

// Декодирование URL-кодированных строк
inline std::string url_decode(const std::string &s) {
  std::string result;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size() && is_hex(s[i + 1]) &&
        is_hex(s[i + 2])) {
      // Декодируем %XX последовательность
      unsigned char high = from_hex(s[i + 1]);
      unsigned char low = from_hex(s[i + 2]);
      result += static_cast<char>(high * 16 + low);
      i += 2;
    } else if (s[i] == '+') {
      // + в URL означает пробел
      result += ' ';
    } else {
      result += s[i];
    }
  }
  return result;
}

// Обрезка пробелов в начале и конце строки
inline std::string trim(const std::string &s) {
  auto is_space = [](int c) { return std::isspace(c); };
  auto start = std::find_if_not(s.begin(), s.end(), is_space);
  auto end = std::find_if_not(s.rbegin(), s.rend(), is_space).base();
  if (start >= end) return "";
  return std::string(start, end);
}

// Разделение строки по разделителю
inline void split(const std::string &s, std::vector<std::string> &out,
                  char delim) {
  std::stringstream ss(s);
  std::string item;
  while (std::getline(ss, item, delim)) {
    out.push_back(item);
  }
}

// Приведение строки к нижнему регистру
inline std::string to_lower(const std::string &s) {
  std::string out = s;
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return out;
}

// Проверка, начинается ли строка с указанного префикса
inline bool starts_with(const std::string &s, const std::string &prefix) {
  return s.rfind(prefix, 0) == 0;
}
} // namespace detail

// Структура входящего HTTP-запроса
struct Request {
  std::string method;           // GET, POST, PUT, DELETE
  std::string path;             // URL путь (/api/cars)
  std::string body;             // Тело запроса (для POST/PUT)
  std::map<std::string, std::string> headers;     // HTTP-заголовки
  std::multimap<std::string, std::string> params; // Query-параметры (?key=value)
  std::map<std::string, std::string> cookies;     // Куки
  std::smatch matches;          // Результаты сопоставления с регуляркой

  // Проверка наличия query-параметра
  bool has_param(const std::string &key) const {
    return params.find(key) != params.end();
  }
  
  // Получение значения query-параметра
  std::string get_param_value(const std::string &key) const {
    auto it = params.find(key);
    if (it != params.end()) return it->second;
    return "";
  }
};

// Структура исходящего HTTP-ответа
struct Response {
  int status = 200;                         // HTTP статус код
  std::string body;                         // Тело ответа
  std::multimap<std::string, std::string> headers; // Заголовки ответа

  // Добавление заголовка
  void set_header(const std::string &key, const std::string &val) {
    headers.emplace(key, val);
  }

  // Установка тела ответа с Content-Type
  void set_content(const std::string &s, const std::string &content_type) {
    body = s;
    set_header("Content-Type", content_type);
  }
};

// Тип функции-обработчика запросов
using Handler = std::function<void(const Request &, Response &)>;

// Основной класс HTTP-сервера
class Server {
public:
  Server() = default;

  // Регистрация обработчиков для разных HTTP-методов
  void Get(const std::string &pattern, Handler handler) {
    get_handlers_.emplace_back(std::regex(pattern), handler);
  }
  void Post(const std::string &pattern, Handler handler) {
    post_handlers_.emplace_back(std::regex(pattern), handler);
  }
  void Put(const std::string &pattern, Handler handler) {
    put_handlers_.emplace_back(std::regex(pattern), handler);
  }
  void Delete(const std::string &pattern, Handler handler) {
    delete_handlers_.emplace_back(std::regex(pattern), handler);
  }

  // Настройка отдачи статических файлов
  void set_mount_point(const std::string &mount, const std::string &dir) {
    mount_dir_ = dir;    // Физическая папка на диске
    mount_path_ = mount; // URL-префикс
  }

  // Запуск сервера
  bool listen(const std::string &host, int port);

private:
  // Пара: регулярное выражение для пути + обработчик
  using RegexHandler = std::pair<std::regex, Handler>;
  std::vector<RegexHandler> get_handlers_;
  std::vector<RegexHandler> post_handlers_;
  std::vector<RegexHandler> put_handlers_;
  std::vector<RegexHandler> delete_handlers_;

  std::string mount_dir_;   // Директория со статическими файлами
  std::string mount_path_;  // Префикс URL для статики

  // Приватные методы обработки запросов
  bool process_request(int sock);
  bool read_request_line(std::istream &strm, Request &req);
  bool read_headers(std::istream &strm, Request &req);
  bool handle_request(const Request &req, Response &res);
  bool handle_file_request(const Request &req, Response &res);
  void write_response(int sock, const Response &res);

  // Маршрутизация запроса к обработчику
  bool routing(const Request &req, Response &res,
               const std::vector<RegexHandler> &handlers);
};

// Реализация метода listen - запуск сервера
inline bool Server::listen(const std::string &host, int port) {
  // Создание TCP-сокета
  int server_sock = socket(AF_INET, SOCK_STREAM, 0);
  if (server_sock < 0) {
    std::cerr << "socket error\n";
    return false;
  }

  // Разрешение повторного использования порта
  int opt = 1;
  setsockopt(server_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  // Настройка адреса сервера
  sockaddr_in svr{};
  svr.sin_family = AF_INET;
  svr.sin_port = htons(port);
  svr.sin_addr.s_addr = INADDR_ANY;
  if (!host.empty()) {
    svr.sin_addr.s_addr = inet_addr(host.c_str());
  }

  // Привязка сокета к порту
  if (bind(server_sock, reinterpret_cast<sockaddr *>(&svr), sizeof(svr)) < 0) {
    std::cerr << "bind error\n";
    detail::close_socket(server_sock);
    return false;
  }
  
  // Начало прослушивания
  if (::listen(server_sock, 10) < 0) {
    std::cerr << "listen error\n";
    detail::close_socket(server_sock);
    return false;
  }

  // Основной цикл сервера
  while (true) {
    // Принятие нового подключения
    sockaddr_in cli{};
    socklen_t clilen = sizeof(cli);
    int sock = accept(server_sock, reinterpret_cast<sockaddr *>(&cli), &clilen);
    if (sock < 0) continue;
    
    // Каждое подключение обрабатываем в отдельном потоке
    std::thread([this, sock]() {
      process_request(sock);        // Обработка запроса
      detail::close_socket(sock);   // Закрытие соединения
    }).detach();
  }
  return true;
}

// Обработка одного HTTP-запроса
inline bool Server::process_request(int sock) {
  // Буфер для чтения (8KB)
  std::array<char, 8192> buf{};
  std::string header;
  
  // Чтение данных из сокета
  ssize_t nread = recv(sock, buf.data(), buf.size(), 0);
  if (nread <= 0) return false;
  header.append(buf.data(), static_cast<size_t>(nread));

  // Поиск конца заголовков (\r\n\r\n)
  auto pos = header.find("\r\n\r\n");
  if (pos == std::string::npos) return false;

  // Разделение на заголовки и тело
  std::string header_part = header.substr(0, pos + 2);
  std::string body_part = header.substr(pos + 4);

  // Парсинг HTTP-запроса
  std::istringstream hstream(header_part);
  Request req;
  if (!read_request_line(hstream, req)) return false;
  if (!read_headers(hstream, req)) return false;

  // Чтение тела запроса если есть Content-Length
  auto it = req.headers.find("Content-Length");
  if (it != req.headers.end()) {
    size_t len = static_cast<size_t>(std::stoi(it->second));
    // Добираем тело если пришло не полностью
    if (body_part.size() < len) {
      size_t remain = len - body_part.size();
      std::string extra;
      extra.resize(remain);
      ssize_t r = recv(sock, extra.data(), remain, 0);
      if (r > 0) body_part.append(extra, 0, static_cast<size_t>(r));
    }
    req.body = body_part.substr(0, len);
  }

  // Обработка запроса
  Response res;
  if (!handle_request(req, res)) {
    // Если не найден обработчик - 404 Not Found
    res.status = 404;
    res.set_content("Not Found", "text/plain");
  }
  
  // Отправка ответа клиенту
  write_response(sock, res);
  return true;
}

// Чтение первой строки запроса ("GET /path HTTP/1.1")
inline bool Server::read_request_line(std::istream &strm, Request &req) {
  std::string line;
  if (!std::getline(strm, line)) return false;
  if (!line.empty() && line.back() == '\r') line.pop_back();
  
  std::istringstream ls(line);
  ls >> req.method >> req.path; // Разделяем метод и путь
  return true;
}

// Чтение HTTP-заголовков
inline bool Server::read_headers(std::istream &strm, Request &req) {
  std::string line;
  while (std::getline(strm, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) break; // Пустая строка - конец заголовков
    
    // Формат: "Header-Name: value"
    auto pos = line.find(':');
    if (pos == std::string::npos) continue;
    
    auto key = detail::trim(line.substr(0, pos));
    auto val = detail::trim(line.substr(pos + 1));
    req.headers[std::move(key)] = std::move(val);
  }
  
  // Парсинг кук из заголовка Cookie
  if (req.headers.find("Cookie") != req.headers.end()) {
    std::string c = req.headers["Cookie"];
    std::vector<std::string> pairs;
    detail::split(c, pairs, ';');
    for (auto &p : pairs) {
      auto eq = p.find('=');
      if (eq != std::string::npos) {
        auto key = detail::trim(p.substr(0, eq));
        auto val = detail::trim(p.substr(eq + 1));
        req.cookies[key] = val;
      }
    }
  }
  
  // Парсинг query-параметров из URL
  auto qpos = req.path.find('?');
  if (qpos != std::string::npos) {
    std::string query = req.path.substr(qpos + 1);
    req.path = req.path.substr(0, qpos); // Оставляем только путь
    
    std::vector<std::string> pairs;
    detail::split(query, pairs, '&');
    for (auto &p : pairs) {
      auto eq = p.find('=');
      if (eq != std::string::npos) {
        // Декодируем URL-кодированные значения
        auto key = detail::url_decode(p.substr(0, eq));
        auto val = detail::url_decode(p.substr(eq + 1));
        req.params.emplace(std::move(key), std::move(val));
      }
    }
  }
  return true;
}

// Маршрутизация запроса
inline bool Server::handle_request(const Request &req, Response &res) {
  // Сначала проверяем статические файлы
  if (req.method == "GET" && handle_file_request(req, res)) return true;
  
  // Затем ищем зарегистрированные обработчики
  if (req.method == "GET") return routing(req, res, get_handlers_);
  if (req.method == "POST") return routing(req, res, post_handlers_);
  if (req.method == "PUT") return routing(req, res, put_handlers_);
  if (req.method == "DELETE") return routing(req, res, delete_handlers_);
  
  return false; // Метод не поддерживается
}

// Поиск обработчика по регулярному выражению
inline bool Server::routing(const Request &req, Response &res,
                            const std::vector<RegexHandler> &handlers) {
  for (auto &h : handlers) {
    std::smatch m;
    if (std::regex_match(req.path, m, h.first)) {
      Request req_copy = req;
      req_copy.matches = m; // Сохраняем результаты сопоставления
      h.second(req_copy, res); // Вызываем пользовательский обработчик
      return true;
    }
  }
  return false; // Обработчик не найден
}

// Обработка запросов к статическим файлам
inline bool Server::handle_file_request(const Request &req, Response &res) {
  if (mount_dir_.empty()) return false;
  
  std::string path = req.path;
  if (path == "/") path = "/index.html"; // Дефолтный файл
  
  // Проверяем, что путь начинается с mount_path_
  if (!detail::starts_with(path, mount_path_)) return false;
  
  // Собираем физический путь к файлу
  std::string base = mount_dir_;
  if (!base.empty() && base.back() != '/') base.push_back('/');
  
  std::string file_path;
  if (mount_path_ == "/") {
    file_path = base + path.substr(1); // Убираем начальный '/'
  } else {
    file_path = base + path.substr(mount_path_.size());
  }
  
  // Открываем файл для чтения
  FILE *fp = fopen(file_path.c_str(), "rb");
  if (!fp) return false;
  
  // Определяем размер файла
  fseek(fp, 0, SEEK_END);
  long len = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  
  // Читаем содержимое файла
  std::string content;
  content.resize(len);
  size_t read = fread(&content[0], 1, len, fp);
  (void)read; // Подавление предупреждения о неиспользованной переменной
  
  fclose(fp);
  
  // Определяем Content-Type по расширению файла
  std::string ct = "text/plain";
  if (path.find(".html") != std::string::npos) ct = "text/html; charset=utf-8";
  else if (path.find(".css") != std::string::npos) ct = "text/css";
  else if (path.find(".js") != std::string::npos) ct = "application/javascript";
  
  res.set_content(content, ct);
  return true;
}

// Формирование и отправка HTTP-ответа
inline void Server::write_response(int sock, const Response &res) {
  std::stringstream ss;
  
  // Статусная строка
  ss << "HTTP/1.1 " << res.status << " \r\n";
  
  // Заголовки ответа
  for (auto &h : res.headers) {
    ss << h.first << ": " << h.second << "\r\n";
  }
  
  // Content-Length (обязательный заголовок)
  if (!res.body.empty()) {
    ss << "Content-Length: " << res.body.size() << "\r\n";
  } else {
    ss << "Content-Length: 0\r\n";
  }
  
  // Конец заголовков
  ss << "\r\n";
  
  // Тело ответа
  if (!res.body.empty()) ss << res.body;
  
  // Отправка данных
  auto data = ss.str();
  send(sock, data.c_str(), data.size(), 0);
}

} // namespace httplib
