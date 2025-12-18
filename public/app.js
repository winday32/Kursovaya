// Простая клиентская логика. Фактические вызовы API будут добавлены после реализации сервера.

// Ожидаем полной загрузки DOM перед выполнением скрипта
document.addEventListener("DOMContentLoaded", () => {
  // Получение DOM-элементов для авторизации
  const loginCard = document.getElementById("login-card");
  const mainView = document.getElementById("main-view");
  const loginInput = document.getElementById("login-input");
  const passwordInput = document.getElementById("password-input");
  const loginButton = document.getElementById("login-button");
  const loginError = document.getElementById("login-error");

  // Элементы основного интерфейса
  const logoutButton = document.getElementById("logout-button");
  const carsTableBody = document.querySelector("#cars-table tbody");
  const carsError = document.getElementById("cars-error");

  // Элементы модального окна для работы с автомобилями
  const addCarButton = document.getElementById("add-car-button");
  const carModal = document.getElementById("car-modal");
  const carModalTitle = document.getElementById("car-modal-title");
  const carSaveButton = document.getElementById("car-save-button");
  const carCancelButton = document.getElementById("car-cancel-button");
  const carModalError = document.getElementById("car-modal-error");

  let editingCarId = null; // ID редактируемого автомобиля (null = создание нового)

  // Универсальная функция для выполнения HTTP-запросов к API
  async function apiRequest(path, options = {}) {
    // Используем Fetch API для отправки запроса
    const res = await fetch(path, {
      credentials: "include", // Включаем куки для сессий (нужно для авторизации)
      headers: {
        "Content-Type": "application/json", // Всегда отправляем JSON
      },
      ...options, // Дополнительные опции (method, body и т.д.)
    });
    
    // Пытаемся разобрать JSON-ответ
    const tryParseJson = async () => {
      try {
        return await res.json();
      } catch (_) {
        return null; // Если не JSON, возвращаем null
      }
    };
    
    // Обработка ошибок HTTP
    if (!res.ok) {
      const maybeJson = await tryParseJson();
      // Берем сообщение об ошибке из JSON или общее сообщение
      const msg = maybeJson && maybeJson.error ? maybeJson.error : "Ошибка запроса";
      throw new Error(msg); // Пробрасываем ошибку дальше
    }
    
    // 204 No Content - нет тела ответа
    if (res.status === 204) return null;
    
    // Успешный ответ - возвращаем разобранный JSON
    const okJson = await tryParseJson();
    return okJson;
  }

  // Функция авторизации пользователя
  async function login() {
    loginError.textContent = ""; // Очищаем предыдущие ошибки
    try {
      // Отправляем логин и пароль на сервер
      await apiRequest("/api/login", {
        method: "POST",
        body: JSON.stringify({
          login: loginInput.value.trim(),
          password: passwordInput.value,
        }),
      });
      
      // Успешный вход - скрываем форму, показываем основной интерфейс
      loginCard.style.display = "none";
      mainView.style.display = "block";
      
      // Загружаем список автомобилей
      await loadCars();
    } catch (e) {
      // Показываем ошибку авторизации
      loginError.textContent = e.message || "Ошибка авторизации";
    }
  }

  // Загрузка и отображение списка автомобилей с фильтрацией
  async function loadCars() {
    carsError.textContent = "";
    carsTableBody.innerHTML = ""; // Очищаем таблицу
    
    try {
      // Собираем параметры фильтрации из формы
      const params = new URLSearchParams();
      const country = document.getElementById("filter-country").value.trim();
      const brand = document.getElementById("filter-brand").value.trim();
      const yearFrom = document.getElementById("filter-year-from").value;
      const yearTo = document.getElementById("filter-year-to").value;
      const available = document.getElementById("filter-available").value;

      // Добавляем только заполненные фильтры
      if (country) params.append("country", country);
      if (brand) params.append("brand", brand);
      if (yearFrom) params.append("year_from", yearFrom);
      if (yearTo) params.append("year_to", yearTo);
      if (available) params.append("available", available);

      // Выполняем запрос с параметрами фильтрации
      const data = await apiRequest("/api/cars?" + params.toString());
      
      // Динамически создаем строки таблицы
      data.forEach((car) => {
        const tr = document.createElement("tr");
        // Генерируем HTML для строки с данными автомобиля
        tr.innerHTML = `
          <td>${car.id}</td>
          <td>${car.name}</td>
          <td>${car.brand}</td>
          <td>${car.model}</td>
          <td>${car.country}</td>
          <td>${car.year}</td>
          <td>${car.price}</td>
          <td>${car.vin}</td>
          <td>${car.available ? "Да" : "Нет"}</td>
          <td>
            <button class="small-btn edit">Изменить</button>
            <button class="small-btn delete">Удалить</button>
          </td>
        `;
        
        // Назначаем обработчики для кнопок в строке
        tr.querySelector(".edit").addEventListener("click", () => openEditModal(car));
        tr.querySelector(".delete").addEventListener("click", () => deleteCar(car.id));
        
        // Добавляем строку в таблицу
        carsTableBody.appendChild(tr);
      });
    } catch (e) {
      // Показываем ошибку загрузки
      carsError.textContent = e.message || "Ошибка загрузки списка автомобилей";
    }
  }

  // Открытие модального окна для добавления нового автомобиля
  function openCreateModal() {
    editingCarId = null; // Режим создания
    carModalTitle.textContent = "Добавление автомобиля";
    
    // Очищаем поля формы
    document.getElementById("car-name").value = "";
    document.getElementById("car-brand").value = "";
    document.getElementById("car-model").value = "";
    document.getElementById("car-country").value = "";
    document.getElementById("car-year").value = "";
    document.getElementById("car-price").value = "";
    document.getElementById("car-vin").value = "";
    document.getElementById("car-available").checked = true;
    
    carModalError.textContent = ""; // Очищаем ошибки
    carModal.style.display = "flex"; // Показываем модальное окно
  }

  // Открытие модального окна для редактирования существующего автомобиля
  function openEditModal(car) {
    editingCarId = car.id; // Сохраняем ID для обновления
    carModalTitle.textContent = "Редактирование автомобиля";
    
    // Заполняем поля формы данными автомобиля
    document.getElementById("car-name").value = car.name;
    document.getElementById("car-brand").value = car.brand;
    document.getElementById("car-model").value = car.model;
    document.getElementById("car-country").value = car.country;
    document.getElementById("car-year").value = car.year;
    document.getElementById("car-price").value = car.price;
    document.getElementById("car-vin").value = car.vin;
    document.getElementById("car-available").checked = !!car.available;
    
    carModalError.textContent = "";
    carModal.style.display = "flex";
  }

  // Сохранение автомобиля для создание или обновления
  async function saveCar() {
    carModalError.textContent = "";
    
    // Собираем данные из формы
    const payload = {
      name: document.getElementById("car-name").value.trim(),
      brand: document.getElementById("car-brand").value.trim(),
      model: document.getElementById("car-model").value.trim(),
      country: document.getElementById("car-country").value.trim(),
      year: Number(document.getElementById("car-year").value),
      price: Number(document.getElementById("car-price").value),
      vin: document.getElementById("car-vin").value.trim(),
      available: document.getElementById("car-available").checked,
    };

    // Валидация обязательных полей
    if (!payload.name || !payload.brand || !payload.model || !payload.country || !payload.year || !payload.price || !payload.vin) {
      carModalError.textContent = "Все поля, кроме наличия, обязательны";
      return;
    }

    try {
      // В зависимости от режима отправляем POST или PUT запрос
      if (editingCarId === null) {
        // Создание нового автомобиля
        await apiRequest("/api/cars", {
          method: "POST",
          body: JSON.stringify(payload),
        });
      } else {
        // Обновление существующего автомобиля
        await apiRequest(`/api/cars/${editingCarId}`, {
          method: "PUT",
          body: JSON.stringify(payload),
        });
      }
      
      // Закрываем модальное окно и обновляем список
      carModal.style.display = "none";
      await loadCars();
    } catch (e) {
      // Показываем ошибку сохранения
      carModalError.textContent = e.message || "Ошибка сохранения автомобиля";
    }
  }

  // Удаление автомобиля
  async function deleteCar(id) {
    // Подтверждение перед удалением
    if (!confirm("Удалить автомобиль?")) return;
    
    try {
      // Отправляем DELETE запрос
      await apiRequest(`/api/cars/${id}`, {
        method: "DELETE",
      });
      // Обновляем список после удаления
      await loadCars();
    } catch (e) {
      alert(e.message || "Ошибка удаления автомобиля");
    }
  }

  // Назначение обработчиков событий

  // Авторизация
  loginButton.addEventListener("click", login);
  passwordInput.addEventListener("keydown", (e) => {
    if (e.key === "Enter") login(); // Ввод по Enter
  });

  // Выход из системы
  logoutButton.addEventListener("click", async () => {
    try {
      await apiRequest("/api/logout", { method: "POST" });
    } catch (_) {
      // Игнорируем ошибки при выходе
    }
    // Возвращаем в состояние неавторизованного пользователя
    mainView.style.display = "none";
    loginCard.style.display = "flex"; // Возвращаем исходный flex-лейаут
    loginError.textContent = "";
    loginInput.value = "";
    passwordInput.value = "";
    carsTableBody.innerHTML = "";
    carModal.style.display = "none";
  });

  // Применение фильтров
  document.getElementById("apply-filters").addEventListener("click", loadCars);
  
  // Работа с модальным окном
  addCarButton.addEventListener("click", openCreateModal);
  carSaveButton.addEventListener("click", saveCar);
  carCancelButton.addEventListener("click", () => {
    carModal.style.display = "none"; // Просто закрываем окно
  });
});
