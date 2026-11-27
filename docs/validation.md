# Отчёт о floating-first переработке

Это исторический снимок первой реализации. Результаты первого реального
внешнего прогона, причины сбоев и последующие исправления находятся в
[external-failures.md](external-failures.md). Успех установки и публикации
по-прежнему не подтверждён.

Дата: 2026-11-27. Исходный коммит: `90d4085e29f3461593ca8b1464f83e225bc84dba`.
Коммит реализации: `7db65f6cb84201ee0cbb516fc4a0eccfcbd22a07` (пока локальный).
Машина: ThinkPad T470, DMI `20HD0001RT`, Intel Core i5-7200U.
T480 в этом прогоне не участвовал.

**Статус: кандидат, не установлен и не опубликован.** Ограничения sandbox
не позволяют выполнить реальные клиентские проверки и запись системных файлов.
Ни один пропуск не считается успешным тестом. Результаты предыдущей версии
не перенесены на новую. Текущая сессия Niri и SDDM не перезапускались.

## Архитектура и изменения

Одна сцена `wlr_scene`, обычные floating-окна, девять общих для мониторов
рабочих столов. Native-окно хранит монитор и координаты относительно него.
Добавлены переключение/перенос между рабочими столами, половины экрана,
привязка при перетаскивании, maximize/minimize/fullscreen и сохранение геометрии,
правила приложений, настройка рамок/мониторов/autostart, IPC и live reload.
Никакого автоматического тайлинга или встроенной панели нет.

wlroots управляет damage, swapchain, аппаратным рендерером и scanout. В кадре
проверяется `wlr_scene_output_needs_frame`; считаются фактические buffer commits.
Постоянного compositor timer, диагностической перерисовки и второй сцены нет.
Файлы конфигурации и XKB-кандидаты готовятся временным worker-потоком; основной
event loop применяет проверенное состояние. Ошибка оставляет прошлый конфиг.
Состояние мониторов проверяется через backend API; при ошибке commit выполняется
попытка восстановления снимка. Невозможность восстановить сам backend завершает
композитор с ошибкой вместо продолжения с неопределённым состоянием.

Добавлены wlroots-протоколы для внешних панелей, clipboard, output management,
capture и session lock, а также lazy XWayland. Их фактическая совместимость
не объявляется подтверждённой до клиентского прогона. Lua в исходной версии
не был реализован; собственного интерпретатора нет. Системный libwacom может
иметь транзитивную зависимость от Lua. Анимаций нет; включение их в конфиге
отклоняется как неподдерживаемое.

Удалены production-модули `camera.c`, `diagnostics.c`, `motion.c`, `canvas.c`,
их заголовки, проекции окон, world/camera transformations, pan/zoom/overview,
сетка, HUD, параметры и bindings. Удалены устаревшие canvas/motion-тесты,
специализированные deployment-скрипты и прежняя документация этой модели.
Старые имена остаются только в миграторе, который удаляет старые настройки.
История Git сохранена.

## Размер

Методика: `wc -l src/main.c src/*/*.c include/*.h`, без tests, generated files,
third_party и документации. Для исходной версии взят снимок Git до изменений.

| Показатель | До | После |
| --- | ---: | ---: |
| Строки C/headers, включая пустые и комментарии | 2901 | 3930 |
| Release ELF, байт | 140096 установленный старый файл | 166752 |

Код вырос из-за новых workspace/IPC/reload/XWayland/protocol handlers; уменьшение
числа строк или размера ELF не заявляется. Новый ELF собран с buildtype=release,
без отдельного strip. SHA-256:
`84a9e8ed656d1ea50711169a1fbcbaf4921de1ee2cf3336e4be21cd57e76b129`.
Все зависимости `ldd` найдены. Desktop-файл и мигрированный TOML валидируются.

## Доступные автоматические проверки

| Конфигурация | Сборка | PASS | FAIL | SKIP |
| --- | --- | ---: | ---: | ---: |
| GCC Debug | успешно | 6 | 0 | 19 |
| GCC Release | успешно | 6 | 0 | 19 |
| ASan, `detect_leaks=0` | успешно | 6 | 0 | 19 |
| UBSan | успешно | 6 | 0 | 19 |

В каждом наборе проходят `unit`, `headless-lifecycle`, `headless-renderer-fallback`,
`wlroots-renderer-probe`, `nested-launcher` и `upgrade-rollback`.
`nested-launcher` проверяет mock-процесс, это не nested GUI.
Lifecycle выполняет пять циклов создания/рендеринга/остановки и пятнадцать циклов
создания/удаления клавиатуры и указателя, hotplug виртуального output, seat caps
и окружение запуска приложений. Upgrade-тест использует изолированные файлы:
успешная установка/откат, ошибка записи с восстановлением, удаление нового файла,
сохранение прав и отказ перезаписывать чужие изменения.

19 пропусков: матрица реальных Wayland-клиентов, socket smoke, runtime integration
и полная session integration. Sandbox запрещает Unix bind и SO_PEERCRED.
В session integration локальные staged/guard-проверки выполнены, но private D-Bus
не запускается, поэтому весь тест отмечен SKIP.

ASan с включённым LeakSanitizer был запущен и завершился ошибкой среды:
`LeakSanitizer does not work under ptrace`. Результат не считается проверкой
отсутствия утечек. Отключение LSan выше позволяет отдельно проверить ASan;
полный внешний скрипт включает `detect_leaks=1`.

Clang Static Analyzer: 14 production C-файлов, 0 диагностик в финальном прогоне.
`git diff --check` и компиляция Python-скриптов также проходят.
Локальные полные журналы: `local/redesign/`, Meson journals — в соответствующих
`build-floating-*/meson-logs/`. Они не публикуются целиком, так как могут содержать
окружение пользователя.

Регрессии новой модели находятся в `tests/headless.c` (workspace isolation,
transfer, minimize/restore, geometry, halves, output removal) и `tests/runtime.py`
(IPC, native/X11 окна, invalid/atomic/SIGHUP reload, lock/unlock/crash/recovery,
idle counters и cleanup). Первые требуют реального wl_client, вторые — сокетов;
пока эти сценарии пропущены.

## Измерения производительности

Проверено **ядро в headless-стенде**, а не установленный compositor-процесс.
`idle-benchmark` связан с теми же Release object files и вызывает production
server_init без серверных Wayland/IPC-сокетов. Нет клиентов, XWayland, панелей,
worker или D-Bus сессии. Renderer — Pixman, output 1920×1080, режимы 60/144 Гц.
Прогрев 0,5 с, измерение 5 с. CPU — разность getrusage(user+system), делённая на
CLOCK_MONOTONIC wall time, процент одного ядра. RSS — resident pages из
`/proc/self/statm` × `_SC_PAGESIZE`. Нули счётчиков — точные значения; CPU с таким
коротким интервалом и малым временем нельзя считать устойчивой оценкой hardware
сессии.

| Режим | Wall, с | CPU, с | CPU одного ядра | RSS, МиБ | Frame callbacks | Buffer commits |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 60 Гц | 5,000079 | 0,000034 | 0,0007% | 17,633 | 0 | 0 |
| 144 Гц | 5,000078 | 0,000030 | 0,0006% | 17,551 | 0 | 0 |

Воспроизведение: `build-floating-release/idle-benchmark 60` и аналогично `144`.
Сырые JSON: `local/redesign/benchmark-60.json`, `benchmark-144.json`.
Они доказывают отсутствие непрерывных кадров в этом пустом стенде, но не
физические 60/144 Гц, input latency, Intel direct scanout или целевые RAM/CPU
установленной сессии. Для последних нужны аппаратные измерения по методике
[manual-testing.md](manual-testing.md).

## Установка, откат и публикация

Фактический старый бинарник: `/usr/local/libexec/rustwood-wm`.
Desktop: `/usr/share/wayland-sessions/rustwood-wm.desktop`.
Exec/TryExec: `/usr/local/bin/rustwood-session`. Имя: **Rustwood WM**.
Эти файлы сейчас остаются прежними.

Подготовлен кандидат:
`local/redesign/upgrade-20261127-125532/`.
Он содержит резервные копии binary/config/desktop/launcher/manifest,
мигрированный TOML, новые файлы, зависимости, plan.json и rollback.sh.
Проверка отката выполнена на изолированных тестовых файлах, не на системных.

Для текущего подготовленного кандидата после полного внешнего прогона:

```sh
sudo python3 /home/kuroki/Projects/rustwood-wm/scripts/upgrade-floating.py apply /home/kuroki/Projects/rustwood-wm/local/redesign/upgrade-20261127-125532
sudo /home/kuroki/Projects/rustwood-wm/local/redesign/upgrade-20261127-125532/rollback.sh
```

Apply откажет без успешного receipt для тех же исходников и того же Release ELF.
Дублирующая сессия не создаётся. SDDM, Niri и GNOME не изменяются.

Remote: [kuroki727/rustwood-wm](https://github.com/kuroki727/rustwood-wm).
Через GitHub connector подтверждены push-права и исходный HEAD main
`90d4085e29f3461593ca8b1464f83e225bc84dba`. CLI fetch в sandbox не разрешает DNS.
Новый опубликованный SHA отсутствует: публикация ждёт клиентских проверок.
Force push и переписывание истории не выполнялись.

Для разблокировки проверок нужно выполнить в обычном Wayland-терминале:

```sh
cd ~/Projects/rustwood-wm
python3 scripts/validate-floating.py
```

Скрипт не устанавливает файлы и не завершает текущую сессию. Он создаёт журнал
и receipt в `local/redesign/external/`; при любом FAIL/SKIP возвращает ошибку.
Попытку запуска Meson вне sandbox автоматическая проверка разрешений отклонила
из-за `sandbox_approval: false`. Установку и публикацию после этого нельзя
объявлять выполненными.

## Непроверенное

Реальные native/X11 окна, управление ими и рабочими столами, IPC/live reload,
layer-shell и fullscreen с внешними панелями, locker и capture, nested GPU,
LSan/утечки на реальных клиентах, аппаратный hotplug/disable/enable и mixed DPI,
Intel GPU/DRM direct scanout, стабильность 60/144 Гц, задержка перетаскивания,
suspend/VT, вход через SDDM, rollback системных файлов, T480 и отдельные запуски
Kitty/Fuzzel/Firefox/GTK/Qt/Island/Chroma/awww/PipeWire portal.
Ограничения реализации дополнительно перечислены в protocol-compatibility.md.
