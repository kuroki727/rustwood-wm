# Camera & Motion Polish — 2026-11-26

> Historical implementation-stage record. For initial public snapshot results and
> subsequent user DRM/SDDM acceptance, see [publication validation](publication-validation.md).

Этап подготовлен в ветке `camera-motion-polish`, поверх существующего
незакоммиченного Infinite Canvas. Исходные изменения пользователя сохранены.
Коммитов, push, установки, изменения Niri/SDDM и запуска GUI/DRM не выполнялось.
Версия кандидата: `rustwood-wm 0.0.1 camera-motion-1`.

## Аудит и причины

Проверены `camera.c`, `canvas.c`, pointer/keyboard input, view/input projection,
output callbacks, scene damage, диагностика и управление физическим seat.

- Alt-pan напрямую назначал новую камеру и пересчитывал проекцию на каждом
  событии мыши. Чувствительность была фиксированной, 1:1, без motion state.
- Axis handler использовал только знак `delta`. Величина и `delta_discrete`
  терялись: маленький touchpad delta и полный detent давали одинаковый шаг.
- Каждая команда сохраняла новый старт и заново запускала smoothstep easing.
  Частый ввод постоянно возвращал анимацию в участок с нулевой скоростью.
- Таймер 8 мс двигал камеру независимо от output frame. Это давало неравномерное
  количество обновлений между кадрами на разных refresh rates и лишние обходы.
- Мировая камера уже использовала double, а формулы world/screen и обратного
  ввода были правильными. Округление происходит в целочисленных scene boxes,
  а не в authoritative world state; архитектура проекции сохранена.
- Damage уже обслуживает wlroots scene: изменение положения/размера зеркал
  повреждает старые и новые области. Отдельный полный redraw или sleep не нужен.
- DRM получает ввод через libinput/wlroots, nested — через Wayland backend.
  Дальше controller и frame path общие. Блокировка commits при неактивном
  физическом seat и запрос кадров после возврата VT сохранены.

Это причины, установленные по коду. Аппаратный frame pacing и субъективное
ощущение плавности в этой среде не измерены.

## Реализация

`server.camera` — отображаемое состояние, `camera_target` — цель ввода.
`camera.c` управляет целями, жестами, чувствительностью и якорем;
`motion.c` содержит небольшую независимую от wlroots интеграцию движения;
`canvas.c` сохраняет чистые преобразования. Scheduling остаётся в `output.c`.

Следование позиции использует `alpha = 1 - exp(-3 * dt / response)`.
Response — время достижения приблизительно 95% неподвижной цели.
Во время drag default 35 мс даёт короткое следование без перезапуска easing.
При развороте сбрасывается непройденный хвост соответствующей координаты.
Скорость инерции оценивается по timestamp устройства, а не скорости обработки
пакета libinput; одинаковые timestamps и uint32 rollover обрабатываются.
Инерция по умолчанию выключена; при включении её экспоненциальный спад и
перемещение интегрируются аналитически. Пауза перед release подавляет инерцию.
Остаток меньше 0.01 экранного пикселя завершает pan; малая ошибка zoom также
завершается точным назначением цели. Бесконечного хвоста нет.

Zoom накопляет `log(target_zoom) += steps * zoom_sensitivity`.
Wheel использует v120 (120 единиц на detent), continuous/finger — `delta / 15`.
Цель масштаба накапливается, а якорь пересчитывается от отображаемой камеры.
Интерполяция origin через inverse scale сохраняет мировую точку под курсором
на каждом кадре. При смене направления непройденный zoom сбрасывается, текущая
камера не прыгает. Reset плавно возвращает `default_zoom`.
С отключённым `zoom_to_cursor` якорем служит центр output под курсором.

Каждый output frame использует общий монотонный clock, затем проецирует сцену
и выполняет commit. Между callbacks нескольких outputs время учитывается один
раз; смешанные частоты не ускоряют движение и не требуют ведущего монитора.
Input запрашивает первый кадр, продолжение запрашивается только при активном
motion. При настоящем buffer commit кадры тактируются backend. Если damage
пустой и commit пропущен, per-output timer ожидает один refresh period
(60 Гц fallback, когда backend не сообщает refresh), затем запрашивает frame.
Это предотвращает idle busy loop без фиктивного полного damage. Такой timer
не двигает камеру сам и отменяется при получении frame; старого camera timer
8 мс, polling, sleeps и новых зависимостей нет.
Сам motion step не выделяет память. Создание новых surface mirrors остаётся
существующей задачей scene projection, а не анимации.

Hit testing, implicit client grabs, сетка и окна используют текущую камеру.
Move/resize замораживает движение камеры при начале grab. Fullscreen,
layer-shell и курсор сохраняют существующие экранные координаты.
Overview по-прежнему может опускаться ниже обычного min_zoom, чтобы показать
далёкие окна; ограничения normal zoom к нему намеренно не применяются.

## Конфигурация

Полный актуальный пример: [config/default.toml](../config/default.toml).

| Параметр | Default | Валидация / значение |
| --- | --- | --- |
| camera.pan_sensitivity | 0.65 | (0, 10], множитель экранного перемещения |
| camera.pan_smoothing | true | false включает прямое следование |
| camera.pan_response_ms | 35 | [0, 10000], 0 отключает следование |
| camera.zoom_sensitivity | 0.08 | (0, 2], log scale на один detent |
| camera.zoom_smoothing | true | false применяет zoom сразу |
| camera.zoom_response_ms | 120 | [0, 10000], 0 применяет zoom сразу |
| camera.zoom_to_cursor | true | иначе центр активного output |
| camera.min_zoom | 0.20 | [0.01, 1] |
| camera.max_zoom | 3.00 | [1, 16] |
| camera.default_zoom | 1.00 | внутри min/max; старт и zoom_reset |
| camera.inertia | false | инерция после release |
| camera.inertia_friction | 8.0 | [0.1, 100], коэффициент в секунду |
| animations.enabled | true | false отключает smoothing и инерцию |
| animations.reduced_motion | false | true отключает smoothing и инерцию |
| camera.diagnostics | false | сетка, HUD и существующая трассировка ввода |

Сохранены `pan_step`, `overview_padding`, `camera.animations`, `zoom_step`,
`animation_ms`. Legacy `zoom_step` переводится в `log(zoom_step)`;
`animation_ms` задаёт оба response, если новые значения не указаны.
Новые response/sensitivity имеют приоритет над legacy параметрами;
`animations.enabled` имеет приоритет над `camera.animations`.
Старые файлы принимаются, но easing теперь экспоненциальный.

NaN/Inf, неверный тип, неизвестный ключ и выход за диапазон отклоняют весь
candidate config до запуска backend. При неудачном `config_load` прежняя
структура не меняется. Live reload в проекте отсутствовал и не добавлен:
после изменения TOML нужен перезапуск тестового экземпляра.

Для полного отключения используйте `[animations] enabled = false` либо
`reduced_motion = true`. Для независимого управления: оба smoothing = false
и `inertia = false` в `[camera]`.

## Диагностика и стоимость

HUD показывает current/target X/Y/zoom, текущую скорость камеры в world units/s,
frame interval в мс, FPS данного output и ANIM=0/1. Это interval между output
callbacks, не GPU render time; в покое остаётся последняя выборка, отдельного
таймера статистики нет. Grid остаётся привязанной к фактической камере.
При pan используется существующая текстура с новой фазой crop;
новый полноэкранный raster нужен при zoom/изменении размера output.
HUD использует небольшой immutable buffer. С диагностикой выключенной эти
буферы не создаются; режим диагностики не подходит для GPU benchmarking.

## Проверки

Выполнен существующий `./scripts/validate.sh` (GCC Debug/Release, Clang,
ASan, UBSan, standalone LSan), затем финальный прогон актуальных исходников.

| Финальная конфигурация | OK | SKIP | FAIL |
| --- | ---: | ---: | ---: |
| GCC Debug | 7 | 17 | 1 |
| GCC Release | 7 | 17 | 1 |
| Clang Debug | 7 | 17 | 1 |
| UBSan | 7 | 17 | 1 |
| ASan, detect_leaks=0 | 7 | 17 | 1 |

Во всех пяти строках единственный FAIL — `session-integration`: приватный
D-Bus не может bind socket (`Operation not permitted`). Та же ошибка
воспроизводится исходным session test из снимка до этапа. Системный
`dbus-run-session -- /bin/true` подтверждает запрет bind; лог сохранён.
17 SKIP — реальные Wayland client/seat проверки и smoke: среда запрещает
`SO_PEERCRED`/bind. Они **не считаются пройденными**.

Первичный ASan с включённым leak detection и standalone LSan завершаются
ошибкой runtime: `LeakSanitizer does not work under ptrace`. Проверка утечек
остаётся незавершённой; ASan повторён с `detect_leaks=0`, без address ошибок
в исполнившихся тестах. UBSan ошибок в исполнившихся тестах не обнаружил.

Новый `camera-motion` проверяет 60/120/144 Гц, объединённые callbacks 60+144,
точную экспоненту, якорь, обратные hit transforms, ограничения масштаба,
серии scroll, разворот, reset, завершение, инерцию и отключение анимаций.
`unit` проверяет новые значения, legacy и атомарный отказ конфигурации.
`headless-lifecycle` исполняет настоящий output loop, v120-only и finger input,
разворот, timestamp скорости, reset, reuse grid raster и завершение.
На статичной headless-сцене проверяется ограниченная частота callbacks во время
движения; после settling проверены **0 новых buffer commits**
и отсутствие обновлений motion clock. Проверка настоящего client hit testing
на каждом кадре добавлена в paired suite, но здесь пропущена вместе с suite.

Microbenchmark чистого motion step: 2 000 000 смешанных pan/zoom шагов за
298.619 мс, около 149.3 нс/шаг, `cc -O2`, Intel i5-7200U.
Это CPU-стоимость интегратора, не скорость compositor, GPU или input latency.
Исходник и результат: `local/camera-motion/bench.c`, `benchmark.txt`.

Логи: `local/camera-motion/*-final.log`, `validation.log`,
`local/validation/run-ftvyZg/`, `build-*/meson-logs/motion-final*.{txt,json}`.
Машиночитаемый итог сохраняется в `local/camera-motion/results.json`.

## Сборка и отдельный кандидат

Из корня репозитория:

```sh
meson setup build-debug --buildtype=debug
meson compile -C build-debug
meson test -C build-debug --print-errorlogs
meson setup build-release --buildtype=release
meson compile -C build-release
meson test -C build-release --print-errorlogs
```

Если каталог уже настроен, достаточно compile/test; для смены параметров
используйте `meson setup --reconfigure`. Полная матрица: `./scripts/validate.sh`.
Отдельный ASan без недоступного здесь leak detector:

```sh
ASAN_OPTIONS=halt_on_error=1:abort_on_error=1:detect_leaks=0 \
  meson test -C build-address --print-errorlogs
```

Release binary, копия TOML, диагностический TOML, guard launcher для TTY и
SHA-256 находятся в `local/camera-motion/rc/`. Это копия из локальной release
сборки, установленный бинарник не заменён. Manifest также содержит хеши
исходников этапа; `stage.patch` показывает изменения относительно снимка,
в отличие от общего git diff, который включает предыдущую работу пользователя.

## Безопасный nested-запуск

В терминале существующей Wayland-сессии:

```sh
cd ~/Projects/rustwood-wm
RUSTWOOD_BINARY="$PWD/local/camera-motion/rc/rustwood-wm" \
  ./scripts/run-nested.sh --config "$PWD/local/camera-motion/rc/config.toml"
```

С диагностикой:

```sh
RUSTWOOD_BINARY="$PWD/local/camera-motion/rc/rustwood-wm" \
  ./scripts/run-nested.sh --config "$PWD/local/camera-motion/rc/diagnostics.toml"
```

Launcher принудительно выбирает Wayland backend, не меняет окружение родителя
и пишет PID/log в `local/nested/session-*`. Выход: Ctrl+C в этом терминале,
Super+Shift+Q внутри Rustwood или закрытие nested output. Не используйте общий
`pkill`. Второй монитор: добавьте `RUSTWOOD_NESTED_OUTPUTS=2` перед командой.
Parent compositor может перехватывать свои bindings; это нужно отличать от
ошибки маршрутизации ввода Rustwood.

## Ручная DRM-приёмка

1. Перейдите на свободный VT (например Ctrl+Alt+F3), выполните настоящий login
   обычным пользователем. Не запускайте из графического терминала, через sudo,
   install-session или SDDM; ничего устанавливать не требуется.
2. PAM/logind должен предоставить `XDG_RUNTIME_DIR` и seat. Guard launcher
   откажет при унаследованном DISPLAY/WAYLAND_DISPLAY, root или неверном runtime.
3. Из этого TTY выполните:

```sh
cd ~/Projects/rustwood-wm
./local/camera-motion/rc/run-drm \
  --config "$PWD/local/camera-motion/rc/config.toml"
```

Launcher — копия существующего `rustwood-session`, с абсолютным путём только
к candidate binary. Он выбирает `drm,libinput`, отдельный D-Bus и пишет лог в
`~/.local/state/rustwood-wm/session-*`. Установленный launcher не используется.

Проверьте короткий и длинный Alt+Button1 drag, мелкие движения, резкий разворот,
остановку, wheel bursts и смену направления, zoom под неподвижным/движущимся
курсором, Super+0, Home/arrows, Overview и возврат. Отдельно проверьте окно
под курсором во время движения, ввод клиента, move/resize, fullscreen,
popups и Alt release посреди pan. При необходимости повторите с diagnostics
TOML и с `inertia = true` в отдельной копии TOML.

На доступных дисплеях 60/120/144 Гц оцените равномерность, задержку и пропуски,
с диагностикой выключенной. ThinkPad eDP может предлагать только 60 Гц;
не форсируйте неподдерживаемые modelines. Для mixed refresh/DPI и внешнего
монитора нужны отдельные аппаратные прогоны. Проверьте VT suspend/resume.
Завершение: Super+Shift+Q или SIGTERM **конкретного PID** из другого TTY,
затем возврат на прежний VT. Niri/SDDM конфигурация не меняется.

## Ограничения и откат

Реальная nested/DRM визуальная приёмка и GPU profiling не выполнены.
Целочисленные destination boxes wlroots дают пиксельную квантизацию границ
на дробных масштабах; мировая камера не округляется. Существующий полный
обход проекции и линейный поиск mirrors требуют отдельного profiling при
большом числе поверхностей. Камера общая для outputs. Утечки и client input
нужно повторно проверить вне sandbox; результаты выше этого не подтверждают.

Для завершения ручного теста достаточно выйти из candidate: установленная
версия не изменялась. Для отката исходников только этого этапа подготовлены:

```sh
python3 local/camera-motion/rollback.py          # список файлов и проверки
python3 local/camera-motion/rollback.py --apply  # восстановить состояние до этапа
```

Rollback проверяет SHA-256 **всех** файлов этапа до записи, отказывается при
последующих правках и восстанавливает только перечисленные файлы из
`before.tar.gz`. Он не использует git reset/clean и сохраняет исходную
незакоммиченную работу. Candidate и логи остаются в ignored `local/`.

## Файлы этапа

- `include/motion.h`, `src/core/motion.c` — чистый интегратор и log zoom.
- `include/config.h`, `src/config/config.c`, `config/default.toml` — параметры,
  defaults, legacy и валидация.
- `include/server.h`, `src/core/camera.c`, `src/core/server.c` — current/target,
  controller и жизненный цикл без таймера.
- `src/input/pointer.c`, `src/output/output.c` — величина ввода и output pacing.
- `src/core/diagnostics.c` — target/velocity/frame HUD и cache сетки при pan.
- `src/main.c` — идентификатор candidate version.
- `tests/motion.c`, `tests/unit.c`, `tests/headless.c`, `meson.build` — проверки.
- `README.md`, `docs/architecture.md`, `docs/camera-motion.md` — документация.

Другие изменения общего git status существовали до этого этапа и не являются
его результатом. Точный список и хеши: `local/camera-motion/stage-files.json`.
