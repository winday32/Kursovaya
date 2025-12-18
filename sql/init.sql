-- Инициализация БД для курсового проекта "Автосалон"

-- 1. Таблица пользователей (система авторизации)
CREATE TABLE IF NOT EXISTS users (
    id SERIAL PRIMARY KEY,                    -- уникальный ID
    login TEXT NOT NULL UNIQUE,               -- Логин
    password_hash TEXT NOT NULL,              -- Хэш пароля в формате "соль:хэш"
    role TEXT NOT NULL CHECK (role IN ('admin', 'lead')) -- Роль с ограничением значений
);

-- 2. Таблица автомобилей
CREATE TABLE IF NOT EXISTS cars (
    id SERIAL PRIMARY KEY,                    -- Уникальный ID автомобиля
    name TEXT NOT NULL,                       -- Название автомобиля
    brand TEXT NOT NULL,                      -- Марка
    model TEXT NOT NULL,                      -- Модель
    country TEXT NOT NULL,                    -- Страна-производитель
    year INT NOT NULL CHECK (year >= 1900 AND year <= 2100), -- Год с ограничением
    price NUMERIC(12,2) NOT NULL CHECK (price >= 0), -- Цена (12 цифр, 2 после запятой)
    vin TEXT NOT NULL UNIQUE,                 -- VIN-номер (уникальный идентификатор)
    available BOOLEAN NOT NULL DEFAULT TRUE,  -- Наличие (по умолчанию "в наличии")
    created_at TIMESTAMP NOT NULL DEFAULT NOW(), -- Дата создания (автоматически)
    updated_at TIMESTAMP NOT NULL DEFAULT NOW()  -- Дата обновления (автоматически)
);

-- 3. Функция для автоматического обновления timestamp
CREATE OR REPLACE FUNCTION set_updated_at()
RETURNS TRIGGER AS $$
BEGIN
  NEW.updated_at = NOW();  -- Устанавливаем текущее время в поле updated_at
  RETURN NEW;             -- Возвращаем измененную запись
END;
$$ LANGUAGE plpgsql;      -- Язык: PL/pgSQL - процедурный SQL для PostgreSQL

-- 4. Триггер, который вызывает функцию перед каждым обновлением
DROP TRIGGER IF EXISTS trg_cars_updated_at ON cars; -- Удаляем если существует
CREATE TRIGGER trg_cars_updated_at
BEFORE UPDATE ON cars                     -- Срабатывает ПЕРЕД обновлением
FOR EACH ROW                             -- Для каждой изменяемой строки
EXECUTE FUNCTION set_updated_at();       -- Выполняет нашу функцию

-- 5. Начальные данные
INSERT INTO users (login, password_hash, role)
VALUES ('admin', '7c8f9a1b2c3d4e5f:3b899b226dedb03738dc87f4ae656bd9cc1a59d2a97a9126bd01587305ae2e6e', 'admin')
ON CONFLICT (login) DO NOTHING;  -- Если пользователь уже есть - ничего не делаем
