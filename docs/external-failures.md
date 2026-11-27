# Разбор первого внешнего прогона и исправления

Исходный прогон: 2026-11-27, ThinkPad T470, Arch Linux + Niri. Проверенные
исходники перечислены в receipt.json; Release SHA-256:
`84a9e8ed656d1ea50711169a1fbcbaf4921de1ee2cf3336e4be21cd57e76b129`.
Оригиналы всех журналов и receipt сохранены в
`local/redesign/external-history/first-failure-20261127/`.

| Конфигурация | Сборка | PASS | FAIL | SKIP |
| --- | --- | ---: | ---: | ---: |
| Debug | успешно | 23 | 2 | 0 |
| Release | успешно | 23 | 2 | 0 |
| ASan + LeakSanitizer | успешно | 21 | 4 | 0 |
| UBSan | успешно | 23 | 2 | 0 |

В receipt эти результаты правильно отмечены passed=false. Ошибок компиляции
и диагностик UndefinedBehaviorSanitizer в первом внешнем прогоне не было.
Вся матрица paired-клиентов, workspace/geometry/headless lifecycle, конфигурация,
session integration и staged upgrade/rollback прошли. Это уточняет прежний
sandbox-отчёт, но не разрешает установку: обязательные проверки ещё не завершены.

## headless-smoke: неверный адрес протокола

Причина — `tests/smoke.py` выбирал первый файл `rustwood-PID-*`, исключая только
`.lock`. После добавления IPC этому шаблону соответствуют два разных сокета:
Wayland stream `rustwood-PID-0` и datagram `rustwood-PID-0.ipc`. Порядок glob
не определён. Выбор `.ipc` приводит к `wl_display_connect` failure (`c.display`),
хотя процесс композитора продолжает работать и напечатал правильный display.

Исправление: общий helper принимает только полное имя `rustwood-PID-[0-9]+`
и тип S_IFSOCK. Readiness использует тот же фильтр; имя клиентского display
больше не перекрывает Python-модуль socket. Добавлена проверка смешанного набора
Wayland/IPC/lock/чужого PID/обычного файла без необходимости bind в sandbox.
Шесть реальных start/client/stop циклов остаются обязательными.

## runtime-integration и nested: ошибочное условие завершения X11

Оба теста дошли до выхода X11-клиента с кодом 0. В состоянии осталось
`xwindows=1, xvisible=0`, и тест ждал `xwindows==0`. Но xwindows считается как
длина списка всех `wlr_xwayland_surface`, включая неотображаемые объекты XWM;
это не число живых окон данного тестового клиента. Сам по себе остаток 1 не
доказывает утечку адаптера. Кому принадлежит оставшийся XID, старый журнал не
содержит, поэтому это не объявляется окончательно подтверждённым до нового прогона.

Исправление проверки без ослабления требования освобождения: lazy XWayland
сначала запускается соединением без прикладного окна. Тест снимает и печатает
исходный список XID и флаги mapped/associated/override_redirect через новый
read-only IPC `xinspect`. Затем трижды создаёт окно и выполняет прежние
workspace/maximize/fullscreen/minimize/restore/close действия. Клиент сообщает
свой XID. После каждого закрытия обязательны одновременно: отсутствие видимых
X11-окон, исчезновение именно этого XID и точное восстановление исходного списка
объектов. Рост списка или потеря исходных объектов по-прежнему завершают тест
ошибкой. Изменять raw-счётчик, скрывать неотображаемые записи или просто убрать
assert не потребовалось.

Дополнительно исправлен production lifecycle: reflow не конфигурирует уже
размэпленные X11-окна, unmap/destroy не отправляет activation/property requests
уничтоженному XID. Это устраняет собственные запросы к уже исчезнувшему окну;
оставшиеся XCB-ошибки, если они есть в новом прогоне, нужно исследовать отдельно.
Добавлен тест 1000 циклов production new/dissociate/destroy callbacks с проверкой
пустого списка и удаления всех listeners. Он не заменяет реальный X11-тест.

Сообщение `Failed to bind socket ... X0: Address already in use` не является
причиной этих тестовых сбоев: текущая сессия уже использует этот номер, а новый
XWayland успешно стартовал на :2. Родительский XWayland и его sockets не трогались.
В headless/Pixman отсутствие glamor приводит к ожидаемому software fallback.
В nested журнал показывает создание GLES renderer после EGL device warnings;
сам nested-тест падает позже на условии счётчика, а не на создании backend.

После исходного assertion обработчик ошибок вызывал `stderr.read()` для pipe,
который уже закрыла `communicate()`. Второй `ValueError` заслонял диагностику.
Теперь stdout/stderr завершённых клиентов сохраняются до закрытия pipe;
ошибочный путь не читает закрытый поток. Это проверяется отдельной регрессией.

## Два ASan-сбоя: EGL/Mesa allocations

`wlroots-renderer-probe` и `headless-renderer-fallback` дали одинаковую сводку:
165778 байт в 1242 allocations. Полный stderr первого стенда сохранён в
`local/redesign/driver-leak-full.txt`.

Ключевое различие от ошибки объектов Rustwood: renderer-probe не связан ни
с одним production object file Rustwood. Он создаёт Wayland display, headless
backend и renderer через wlroots и вызывает соответствующие destroy-функции.
Стек двух direct leaks (368 и 32 байта) начинается в `libEGL_mesa.so.0`, далее
следуют EGL/wlroots creation; indirect leaks находятся в EGL/Gallium. В стеке
также есть неудачная EGL device enumeration при загруженных Mesa и NVIDIA EGL
vendors. Журнал локализует утечку в цепочке выбора renderer → EGL/Mesa, но
не доказывает, что именно виновато: библиотека драйвера или cleanup одной из
неудачных попыток wlroots. Утечка не объявляется исправленной.

Оба исходных теста остаются в обязательной матрице с detect_leaks=1. Не добавлены
LSan suppressions, ignore_object, принудительный Pixman вместо автоматического
renderer или исключение suite из критерия успеха. Новый внешний прогон дополнительно
сохраняет минимальные стенды: три create/destroy подряд, обратный порядок teardown
renderer/backend и Mesa-only EGL vendor selection в окружении одного процесса.
Эти сравнения нужны для установления причины; они не заменяют исходный тест.
Любой их nonzero return code также запрещает успешный receipt. Окружение текущей
сессии и файлы системных драйверов не меняются.

В sandbox нет `/dev/dri`, Unix bind запрещён, LeakSanitizer не работает под
ptrace. В нём нельзя подтвердить устранение аппаратной EGL-утечки. Системные
Mesa/NVIDIA/wlroots не переустанавливались, чтобы не затрагивать работающий Niri.

## Исправления общего runner

- Buildtype, sanitizer и b_ndebug=false задаются также при --reconfigure;
  существующий build tree не может незаметно подменить тип проверки.
- ASan всегда включает detect_leaks=1; наследуемые LSAN_OPTIONS удалены, поэтому
  внешние suppressions не превращают ошибку в успех.
- Старый журнал не используется, если setup/compile не дошли до тестов.
  Сравниваются число, имена и результат каждого теста; SKIP не допускается.
- Meson печатает полный stderr (`--max-lines 0`), а отдельные JSON сохраняют
  stdout/stderr без копирования окружения пользователя.
- Предыдущий прогон архивируется. Старый receipt убирается до нового запуска,
  итоговый записывается атомарно и содержит статусы каждого этапа, nested, idle,
  дополнительные driver probes, fingerprint исходников и hash Release ELF.
- Ошибка nested/idle/дополнительной диагностики тоже запрещает passed=true.

Эти условия покрыты test-infrastructure, включая искусственно оставленный
успешный журнал при ошибке setup, SKIP и повторяющееся имя вместо отсутствующего
теста. Ожидаемые INCOMPLETE в stdout этого unit-теста относятся к его временным
фикстурам, не к реальным build trees.

## Доступный повторный прогон после исправлений

Debug, Release, ASan без LSan (только из-за ptrace) и UBSan собраны. В каждом
27 тестов: **8 PASS, 0 FAIL, 19 SKIP**. Два новых PASS — test-infrastructure и
xwayland-lifecycle. Новые реальные socket/X11/lock/nested пути ещё требуют
внешнего запуска. Все Python-файлы компилируются, git diff --check проходит;
Clang Static Analyzer: 14 production C-файлов, 0 диагностик.

Одна команда из обычного Wayland-терминала:

```sh
cd ~/Projects/rustwood-wm && python3 scripts/validate-floating.py
```

Если EGL-утечка повторится, весь прогон правильно останется FAIL; установка
и публикация будут заблокированы, а полный driver stderr и сравнения останутся
в local/redesign/external/. Не требуется запускать отдельные команды вручную.

## Сохранность установки

Текущий старый binary/config/desktop/launcher сохранён; установка не выполнялась.
Свежий snapshot/candidate: `local/redesign/upgrade-20261127-131310/`, с migrated
config, before/after файлами, планом, dependency check и rollback.sh. После полного
успешного receipt этот кандидат можно применить; при изменении Release или
исходников prepare надо повторить. Старые snapshot-каталоги также сохранены.

```sh
sudo python3 /home/kuroki/Projects/rustwood-wm/scripts/upgrade-floating.py apply /home/kuroki/Projects/rustwood-wm/local/redesign/upgrade-20261127-131310
sudo /home/kuroki/Projects/rustwood-wm/local/redesign/upgrade-20261127-131310/rollback.sh
```

Apply проверяет receipt, fingerprint исходников, SHA-256 бинарника и исходных
системных файлов. Неуспешные/устаревшие проверки не разрешают замену. Название
Rustwood WM и существующий desktop-path сохраняются. Niri, Island, Chroma, SDDM
и текущая пользовательская сессия не изменялись. Публикация main также ждёт
полного успешного прогона; force push не используется.
