# Rustwood WM — Phase 1.1: отчёт проверки foundation

> Исторический отчёт Phase 1.1. Найденные при внешнем запуске ошибки протокола
> и неверное ожидание renderer-теста исправляются в Phase 1.2; текущие результаты
> и команды см. в [успешной внешней сводке 20/20](external-debug-validation.md)
> и [Protocol Compatibility Fix](protocol-compatibility.md).

Работа выполнена в `develop/compositor-foundation` поверх `3895216`.
Системные пакеты теперь доступны. Полный композитор собран GCC и Clang,
ядро запускается и выполняет headless-рендеринг. **Полная готовность MVP ещё
не подтверждена:** sandbox не позволяет выполнить реальный Wayland client/server
обмен, а LeakSanitizer аварийно завершается. Интерактивного GUI-запуска не было.

## Окружение и совместимость API

| Компонент | Фактическая версия |
| --- | --- |
| wlroots / пакет Arch | pkg-config `wlroots-0.20` 0.20.2 / `wlroots0.20 0.20.2-1` |
| wayland-protocols | 1.50 / пакет 1.50-1 |
| Wayland server, client, scanner | 1.26.0 |
| xkbcommon | 1.13.2 |
| GCC | 16.2.1 |
| Clang | 23.1.5 |
| Meson / Ninja | 1.12.1 / 1.13.2 |
| Стандарт проекта | C17 |

Проверка выполнена по установленным заголовкам `/usr/include/wlroots-0.20`,
фактической линковкой и исполнением headless-кода. Все compositor-модули,
тестовый клиент и harness компилируются с `-Wall -Wextra -Wpedantic -Werror`.
Отключения предупреждений, подмены wlroots или обхода проверок peer credentials нет.
Системные библиотеки остаются библиотеками Arch; sanitizer-инструментация
применяется к исходникам проекта и включённому TOML-парсеру.

## Исправления и ревью владения

1. **Подписки при уничтожении backend.** Первый настоящий smoke-запуск обнаружил
   SIGABRT в `wlr_backend_finish`: список подписчиков `new_input` оставался
   непустым. Теперь подписки верхнего уровня явно снимаются до уничтожения их
   владельцев. Обработчик внешнего уничтожения backend также отсоединяет
   `new_input`, `new_output` и собственную destroy-подписку. `rw_unlisten`
   допускает частичную инициализацию и повторное снятие.
2. **Конфликт с libc.** Глобальный helper `listen` переименован в `rw_listen`.
   Старое имя конфликтовало с декларацией POSIX `listen(int,int)` при подключении
   `sys/socket.h` и создавало риск перехвата одноимённого символа libc.
3. **Socket errors.** Новые имена сокета пробуются только при конфликте адреса/
   блокировки. При EPERM и других неповторяемых ошибках запуск прекращается
   сразу, вместо ста одинаковых попыток.
4. **Popup scene lifetime.** Popup wrapper наблюдает уничтожение своего scene
   node, обнуляет scene pointer и `xdg_surface.data`, освобождает ещё живое дерево
   при уничтожении роли. Это покрывает оба порядка: сначала protocol object либо
   сначала родительское scene tree. При ошибке выделения wrapper дерево очищается.
   Этот код прошёл ревью и компиляцию; протокольный runtime-путь остаётся непроверенным.
5. **Keyboard enter.** Список нажатых клавиш при смене фокуса фильтруется от
   перехваченных compositor shortcuts. Перехват отмечается до действия, которое
   может переключить фокус. Это предотвращает передачу клиенту клавиши, отпускание
   которой композитор затем поглотит. Wire-проверка требует разрешённых клиентов.

6. **Переполнение геометрии.** Дополнительный граничный тест воспроизвёл
   UBSan error при отрицании `INT_MIN` в resize. Расчёты размеров/центровки
   переведены на 64-битные промежуточные значения, координаты ограничиваются
   диапазоном `int`. Дельты указателя проверяются до преобразования из `double`.
   Тесты `INT_MIN`/`INT_MAX` включены в постоянный набор; после исправления UBSan
   проходит. Новых placement или resize-возможностей это не добавляет.

Основной порядок cleanup сохранён: пометить shutdown, отключить клиентов,
снять серверные подписки, уничтожить backend с выходами/вводом, cursor manager/
cursor, scene/layout, allocator/renderer, signal sources и display. View wrappers
владеют своими scene wrappers; протокольные объекты принадлежат wlroots. Unmap
сбрасывает заимствованные focus/grab pointers, shutdown подавляет выбор следующего
фокуса. Корректность всех путей с живыми xdg-объектами нельзя считать доказанной
без оставшегося клиентского прогона и проверки утечек.

Новых пользовательских функций, CLI-режимов и протоколов не добавлено. Core
скомпонован в локальную static library, чтобы тесты и executable использовали
те же объектные файлы. Внутренний флаг `server_init(..., create_socket)` позволяет
harness не открывать listening socket; основной CLI всегда передаёт `true`.
Тестовый control FD существует только между harness и тестовым клиентом.

## Полная матрица сборки и тестов

Последний полный прогон: `local/validation/run-lN1ZHW/`.
Каждая сборка содержит основной binary, общий core, unit runner, реальный
Wayland smoke-client и headless-driver.

| Вариант | Сборка | Unit | Headless lifecycle | Launcher | Реальные клиенты |
| --- | --- | --- | --- | --- | --- |
| GCC Debug | PASS | PASS, 608 проверок | PASS | PASS | 2 SKIP: sandbox |
| GCC Release | PASS | PASS, 608 проверок | PASS | PASS | 2 SKIP: sandbox |
| Clang Debug | PASS | PASS, 608 проверок | PASS | PASS | 2 SKIP: sandbox |
| GCC UBSan | PASS | PASS | PASS | PASS | 2 SKIP: sandbox |
| GCC ASan | PASS | FAIL: LSan fatal | FAIL: LSan fatal в дочернем процессе | FAIL: LSan fatal в real CLI | FAIL/заблокировано средой |
| GCC LeakSanitizer отдельно | PASS | FAIL: LSan fatal | FAIL: LSan fatal в дочернем процессе | FAIL: LSan fatal в real CLI | FAIL/заблокировано средой |

Для каждого из четырёх успешных вариантов Meson сообщает **3 OK, 2 SKIP, 0 FAIL**.
Для ASan и standalone LSan — **5 FAIL**, полного успешного sanitizer-прогона нет.
Скрипт `validate.sh` возвращает ненулевой код из-за этих ошибок и сохраняет все
результаты; он больше не прекращает матрицу на первом неуспешном варианте.

Диагностика sanitizer:

```text
LeakSanitizer has encountered a fatal error.
HINT: LeakSanitizer does not work under ptrace (strace, gdb, etc)
```

Standalone LSan выходит с кодом 23, ASan с LSan завершается SIGABRT. Ошибка
воспроизводится даже для `rustwood-wm --help`. Leak detection не отключалась.
По этим результатам нельзя утверждать, что утечек нет или ASan пройден.

Дополнительно прошли `sh -n`, `python3 -m py_compile`, `git diff --check`, реальные
CLI-вызовы `--version` и `--config config/default.toml --check-config`.

## Что фактически выполнено без GUI

**Unit:** валидная и повреждённая TOML-конфигурация, отсутствие необязательного/
явного файла, неверные типы/цвета/placement/bindings, unknown keys, неизменность
старого config при ошибке, 100 load/free циклов; центровка, отрицательные координаты,
oversized окна, INT_MIN/INT_MAX, min/max resize и якорные края; циклический выбор mapped-окон,
пропуск unmapped и удаление активного кандидата.

**Headless lifecycle:** пять полных init/run/finish циклов с настоящими wlroots
headless backend, pixman renderer, allocator, scene, seat, cursor и xdg-shell.
Проверяются buffer commits и чтение пикселя framebuffer: фон действительно
`#181614`. В каждом цикле создаётся дополнительный headless output, применяется
request-state resize 800×600 → 640×480 и выход уничтожается. Выполнены 15 циклов
создания/снятия synthetic keyboard и pointer через реальные input handlers,
включая XKB и передачу событий seat. Event loop завершается настоящими SIGINT и
SIGTERM. Тестовые таймеры ограничивают прогон, production-код не содержит polling.

**Spawn isolation:** настоящий `ACT_TERMINAL` запускает отдельный process через
fork/exec/setsid. Проверены дочерний `WAYLAND_DISPLAY`, удаление `DISPLAY`,
`WAYLAND_SOCKET` и IPC-переменных Niri/Sway/Hyprland, XDG desktop/session values,
отдельная session и SIGCHLD reaping. Родительское окружение не меняется. В этом
тесте socket name контрольный; реальное подключение приложения ещё не проверено.

**Nested launcher:** собственный mock child подтверждает принудительные
`WLR_BACKENDS=wayland`, `WLR_WL_OUTPUTS=1`, сохранение parent display для backend,
удаление унаследованного socket FD, PID/log/exit-status файлы и адресную передачу
SIGINT/SIGTERM. Реальный binary запускается через launcher только с `--help`,
до создания backend. Nested GUI не открывался.

**Ошибки запуска:** выполнены CLI/config failure cases, неверный backend,
неверный renderer, отсутствующий runtime directory и отказ при создании сокета.
После исправления cleanup завершается с exit 1, без прежнего wlroots assertion.

## Реальные Wayland-клиенты: блокировки и оставшаяся работа

Обычный socket smoke сталкивается с `bind(AF_UNIX): EPERM`. Альтернативный
socketpair разрешён, но `getsockopt(SO_PEERCRED)` возвращает EPERM; вследствие
этого настоящий `wl_client_create` возвращает NULL. Credentials не подменялись,
security checks libwayland не отключались. Тесты явно завершаются SKIP (77) при
подтверждённом запрете среды; другие ошибки остаются ошибками тестов.

`headless-paired` и `tests/client.c` подготовлены и скомпилированы для:

- Реальных xdg map/unmap/remap/destroy, frame callbacks и повторных циклов.
- Focus activation, stacking и scene hit testing, переключения и восстановления
  фокуса после уничтожения активного окна.
- Super+mouse move/resize, min/max configure, client-initiated move/resize с
  настоящим button serial, отказа неверным serial.
- Popup configure/map, scene hit testing, удаления и закрытия окна по xdg close.
- Уничтожения окна во время grab и завершения сервера с живыми окнами и popup.

**Этот набор ещё не прошёл runtime-валидацию.** Компиляция harness не доказывает
корректность его ожиданий и client-facing кода. До прохождения набора остаются
непроверенными реальные xdg lifetimes, focus/stacking, интерактивные операции,
popup input/grabs, shutdown с подключёнными клиентами и подключение Kitty к
новому socket. Нативный GPU renderer, nested output и физический ввод тоже
ожидают ручной проверки. Запреты sandbox не обходились.

## Команды продолжения и первого ручного запуска

Сначала из своего обычного терминала, вне ограниченной командной среды,
выполнить только неинтерактивные тесты:

```sh
cd ~/Projects/rustwood-wm
./scripts/validate.sh
```

Проверить все FAIL/SKIP и сохранить напечатанный путь логов. Отдельно прогнать
клиентский набор можно так (только headless, без GUI):

```sh
meson test -C build-debug headless-paired headless-smoke --print-errorlogs
```

Для первого ручного запуска внутри существующей Niri-сессии:

```sh
cd ~/Projects/rustwood-wm
./build-debug/rustwood-wm --config "$PWD/config/default.toml" --check-config
./scripts/run-nested.sh --debug
```

Launcher печатает точный PID и путь `local/nested/session-*/compositor.log`.
Завершение: **Ctrl+C в терминале launcher**, **Super+Shift+Q внутри Rustwood**
или `kill -TERM PID` с напечатанным PID. Не использовать завершение по имени
процесса. Следовать [ручному чеклисту](manual-testing.md). Если Niri перехватывает
Super-комбинации, использовать только отдельный config внутри проекта, без
редактирования конфигурации родительской сессии.

Niri, Island, Chroma, пользовательские конфигурации, службы и автозагрузка не
изменялись. Пакеты не устанавливались агентом. Никакой интерактивный GUI, DRM
session, глобальная установка, публикация или релиз не выполнялись.
