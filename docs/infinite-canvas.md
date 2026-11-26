# Infinite Canvas MVP — реализация и проверка

> Historical implementation-stage record. For initial public snapshot results and
> subsequent user DRM/SDDM acceptance, see [publication validation](publication-validation.md).

Обновление после ручной приёмки: [диагностика, исправления, новый кандидат и откат](canvas-repair.md).
Результаты ниже описывают предыдущий этап.

Реализованы мировые координаты окон, независимая камера, проекция в экранные
координаты, zoom относительно курсора, преобразование ввода, Overview и анимации.
Изменения находятся в рабочем дереве; установленная сессия не заменялась.
Niri, настройки SDDM, DRM/libseat lifecycle и session launcher не изменялись
в рамках этого этапа. Новый запуск на физическом оборудовании не выполнялся.

## Координатная модель и этапы

1. `include/canvas.h`, `src/window/canvas.c`: чистая математическая модель.
   `screen = (world - camera.origin) * camera.zoom`,
   `world = screen / camera.zoom + camera.origin`.
   Screen здесь означает логические координаты общего output layout, а не
   физические пиксели конкретного монитора. Отрицательные координаты допустимы.
2. `view.world` хранит авторитетную позицию окна в `double`. Камера имеет
   отдельные current/target/from состояния. Изменение камеры не перемещает окна
   в мире. Map размещает окно около центра видимой области текущего output.
   Hotplug больше не возвращает удалённые окна в границы экрана.
3. `src/core/camera.c`: отдельная world scene содержит нативные xdg-деревья
   окон, subsurfaces и popups. В output scene находятся проекции поверхностей
   и рамок. Mirror surface helpers сохраняются между кадрами и удаляются при
   уничтожении исходных nodes; буферы не копируются через CPU. Положение и
   destination size проекции вычисляются из world + camera. Логическая геометрия
   клиента и его размер configure при zoom не меняются.
4. Hit-testing сначала проверяет экранные top/overlay слои, затем переводит
   указатель в мир и проверяет нативные деревья окон в обратном Z-порядке,
   затем background/bottom слои. Клиент получает surface-local координаты.
   Дельты move/resize делятся на zoom; resize сохраняет min/max constraints.
   Client initiated grabs сохраняют проверку serial. Implicit pointer grab
   сохраняет исходную поверхность и её координаты при выходе за input region.
5. При zoom мировая точка под курсором сохраняет экранное положение. Анимация
   использует smoothstep для origin и обратного zoom: это сохраняет anchor
   также на промежуточных кадрах. Новое действие начинает анимацию с текущего
   состояния; интерактивный drag отменяет незавершённую анимацию. Событийный
   таймер работает только во время перехода. `animations = false` отключает его.
6. Overview вписывает границы mapped-окон в output под курсором, включая окна
   вне видимой области. Выбор левой кнопкой фокусирует окно, восстанавливает
   прежний zoom и центрирует камеру на нём. Повторный Overview возвращает
   сохранённую камеру. Геометрия Overview обновляется при map/unmap, изменении
   размеров окон и layout. `cycle_focus` остаётся доступным действием TOML и
   также переносит камеру к выбранному окну.

Layer-shell и его popups остаются в исходном output scene. Курсор обслуживает
существующий `wlr_cursor`; на него zoom не действует. Clipping, преобразование
логических координат в физические пиксели, output scale и output transform
выполняет wlroots при рендеринге каждого output. Камера общая для всех outputs:
мониторы показывают соседние участки одной плоскости.

## Управление и TOML

| Привязка | Действие TOML |
|---|---|
| Super + Button1 drag | `move_window` |
| Super + Button3 drag | `resize_window` |
| Alt + Button1 drag | `pan_camera` |
| Alt + ScrollUp / ScrollDown | `zoom_in` / `zoom_out` |
| Super + Tab | `overview` |
| Super + Left / Right / Up / Down | `camera_left` / `camera_right` / `camera_up` / `camera_down` |
| Super + Home | `camera_home` |
| Super + 0 | `zoom_reset` |

`camera_home` сбрасывает origin; `zoom_reset` сбрасывает zoom к 1 относительно
курсора. Шаг стрелок задаётся в экранных логических пикселях. Шаг scroll задаётся
множителем на событие. Во время window drag камера не меняется; pan работает
также на пустом фоне. При Overview выбор окна не отправляет клиенту клик.

Все привязки заменяемы через `[keybindings]`. Параметры `[camera]`:

```toml
[camera]
animations = true
min_zoom = 0.1
max_zoom = 4.0
zoom_step = 1.15
pan_step = 200.0
animation_ms = 160.0
overview_padding = 40.0
```

Принимаются целые и дробные числовые значения. Некорректные типы, NaN,
неизвестные параметры, недопустимые диапазоны и дубли привязок отклоняются.
Допустимые min_zoom: 0.01–1, max_zoom: 1–16. Overview может выходить ниже
обычного min_zoom, чтобы включить удалённые окна (численный минимум 1e-12).

Существующий пользовательский `[keybindings]` полностью заменяет defaults.
Для включения новых привязок в уже установленной конфигурации необходимо
перенести соответствующие строки из `config/default.toml`, сохранив свои
terminal/launcher/layout. Пользовательский конфиг автоматически не менялся.

## Результаты автоматической проверки

| Сборка | Результат |
|---|---|
| GCC Debug | 21/21 PASS |
| GCC Release | 21/21 PASS |
| GCC UBSan | 21/21 PASS |
| GCC ASan + LSan | 20/21 PASS; lifecycle FAIL из-за утечек EGL/Mesa |
| ASan lifecycle, отдельно с `detect_leaks=0` | PASS; это не проверка отсутствия утечек |

Unit: 697 проверок, включая прежние config/policy/focus проверки. Добавлены
round-trip и anchor zoom при разных масштабах, отрицательные и большие
координаты, промежуточные кадры интерполяции, границы hit-testing, fit в output
с отрицательным origin и строгая валидация TOML.

Paired headless использует реальные Wayland-клиенты и production compositor:
проверены масштабы 0.1/0.5/1/2/4, world около (-1e9, -2e6), клиентские local
координаты, move/resize, pointer grabs за input region, pan и обе стороны
scroll, Overview/выбор, завершение настоящего animation timer, popups при zoom,
layer-shell при изменённой камере. Второй headless-output имеет scale 1.5 и
отрицательный origin, первый — scale 1. Проверяются реальные пиксели окна
с обеих сторон границы outputs, а не только значения преобразований.
Удаление output сохраняет мировую позицию окна.

Сохранены регрессии lifecycle, ввода, старых версий xdg/seat, map/unmap/destroy,
focus, min/max resize, invalid serial, layer-shell, nested launcher,
изоляции окружения spawned clients и session integration в staging.
Тесты реальных клиентов запускались вне песочницы, блокирующей SO_PEERCRED;
SKIP из-за этой блокировки не засчитывался как PASS.

LSan: lifecycle включает существующий тест неизвестного `WLR_RENDERER`, который
выбирает EGL/GLES fallback. Direct allocations в отчёте находятся в
`libEGL_mesa.so`, косвенные — также в Gallium. На проверенной системе сообщение:
165778 bytes / 1242 allocations. Это ограничение полного sanitizer-прогона;
утечки не подавлялись в основном отчёте. Отдельный прогон с выключенным LSan
проверяет ошибки доступа ASan, но не отменяет результат FAIL.

Журналы: `build-{debug,release,address,undefined}/meson-logs/testlog.txt`;
отдельный диагностический журнал:
`build-address/meson-logs/asan-lifecycle-no-lsan.txt`.

## Сборка и отдельный nested-кандидат

Из корня репозитория, без sudo:

```sh
meson compile -C build-debug
meson test -C build-debug --print-errorlogs
meson compile -C build-release
meson test -C build-release --print-errorlogs
python3 scripts/prepare-canvas-candidate.py
```

Если build directories ещё нет:
`meson setup build-debug --buildtype=debug` и
`meson setup build-release --buildtype=release`.
Packaging сохраняет копии бинарников, конфигурации, launcher, отчёта,
SHA-256-манифест и test logs в `local/infinite-canvas-candidate/`.
Существующий кандидат не перезаписывается: для следующего используйте
`--dest local/infinite-canvas-candidate-2`.

Из существующей Wayland-сессии:

```sh
./local/infinite-canvas-candidate/run-nested.sh --debug
RUSTWOOD_NESTED_OUTPUTS=2 ./local/infinite-canvas-candidate/run-nested.sh --debug
RUSTWOOD_BINARY="$PWD/local/infinite-canvas-candidate/bin/rustwood-wm-release" \
  ./local/infinite-canvas-candidate/run-nested.sh
```

Launcher принудительно использует `WLR_BACKENDS=wayland`, создаёт собственный
socket, PID и лог, не переключает родительскую сессию. Логи кандидата находятся
в `local/infinite-canvas-candidate/local/nested/session-*/`.
Остановить: Ctrl+C в запустившем терминале либо Super+Shift+Q внутри Rustwood.
При перехвате Super родительским compositor используйте временный candidate
TOML с привязками Alt; конфигурацию Niri менять не требуется.

Ручная проверка: открыть 3 окна; увести одно далеко в отрицательные координаты;
выполнить pan, оба направления zoom, ввод текста и выделение мышью; move/resize
при 0.1, 0.5, 1, 2 и 4; Overview и выбор каждого окна; повторное переключение
Overview для возврата; Home и 0; повторить с `animations=false`. Проверить панель,
launcher и popups, границу двух nested outputs, закрытие окна во время перехода.

## Установка после ручной проверки и явного подтверждения

В этом этапе выполнена только установка в staging под `local/`. Команды ниже
для будущего применения; рабочая сессия сейчас не обновляется.

Сначала staging без root, в новый пустой каталог:

```sh
./scripts/install-session.sh \
  --binary "$PWD/local/infinite-canvas-candidate/bin/rustwood-wm-release" \
  --destdir "$PWD/local/infinite-canvas-install-review"
```

После подтверждения и выхода из Rustwood сохраните установленные Rustwood-файлы:

```sh
sudo tar -C / -cpf "$PWD/local/rustwood-before-canvas.tar" \
  usr/local/libexec/rustwood-wm usr/local/bin/rustwood-session \
  usr/share/wayland-sessions/rustwood-wm.desktop \
  usr/local/share/rustwood-wm/session-files.json
sudo ./scripts/install-session.sh \
  --binary "$PWD/local/infinite-canvas-candidate/bin/rustwood-wm-release"
```

Installer проверяет manifest и отказывается затирать неизвестные/изменённые
файлы. Он устанавливает только Rustwood binary, его launcher, session entry
и ownership manifest. Конфигурация SDDM и файлы Niri не затрагиваются.
Перед ручным изменением пользовательского TOML сохраните его отдельную копию.
Откат Rustwood-файлов из TTY после выхода из Rustwood:

```sh
sudo tar -C / -xpf "$PWD/local/rustwood-before-canvas.tar"
```

Пользовательский TOML при откате восстановите из собственной копии, если
изменяли его: прежний compositor не понимает новую секцию `[camera]`.

## Известные ограничения

- Повторный физический DRM/SDDM login и визуальная ручная nested-проверка в этом
  этапе не выполнялись. Автоматические регрессии не заменяют эти проверки.
- Камера общая; независимых камер для каждого output нет. Конфигурация размещения
  outputs по-прежнему определяется существующим автоматическим layout.
- Overview сохраняет пространственное расположение и Z-порядок. Перекрытые окна
  выбираются по верхнему; отдельного списка и клавиатурной навигации нет.
  При огромном расстоянии между окнами они становятся меньше пикселя и выбирать
  их мышью трудно; `cycle_focus` позволяет последовательно перейти к ним.
- Double имеет конечную точность; экранные destination boxes округляются до
  логического пикселя. Это может давать небольшое дрожание/расхождение границ на
  дробных масштабах. Мировые позиции не ограничены размером монитора.
- Проекция выполняет полный обход поверхностей; поиск mirror линейный. Большое
  число окон/subsurfaces требует дальнейшей оптимизации и profiling на GPU.
- Физические mixed-DPI, rotated outputs и сложные синхронизированные subsurfaces
  ещё требуют аппаратной проверки. Pixel-тест использует pixman и scale 1/1.5.
- Существующие ограничения floating MVP сохраняются: без Xwayland, tiling,
  fullscreen/maximize policy и сохранения canvas после перезапуска.
