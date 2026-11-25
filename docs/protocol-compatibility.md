# Phase 1.2 — Protocol Compatibility Fix

> После внешнего прогона пользователь подтвердил 10 PASS, 1 FAIL, 0 SKIP:
> все xdg-shell compatibility cases пройдены. Оставшийся headless-smoke failure
> и последующая проверка seat описаны в [Seat capabilities fix](seat-capabilities.md).

Исходный коммит: `f20efc6`, ветка `develop/compositor-foundation`.
Исправления касаются совместимости протокола и тестовой диагностики.
Новых оконных режимов, CLI-функций композитора и системных настроек нет.

## Причина SIGABRT

В исходниках найден один production-вызов
`wlr_xdg_toplevel_set_wm_capabilities` — initial commit в `src/window/view.c`.
Он выполнялся без проверки версии. При этом `server.c` создавал xdg-shell global
с версией 3, а smoke-client использовал `min(advertised, 3)`: в данном случае
согласовывалась v3. Это подтверждается исходниками и журналом ручного запуска
`local/validation/run-GCNVbO/build-debug-test.log`.

Assertion wlroots проверяет версию **global**:
`client->shell->version >= XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION` (5).
Вызов на global v3 закономерно завершал compositor harness с SIGABRT; ошибка
roundtrip клиента была следствием разрыва соединения, а не отдельной причиной.

Теперь global объявляет **v5**, минимальную версию для уже предусмотренной
WM capabilities metadata. Непосредственно перед setter проверяется
`wl_resource_get_version(toplevel->resource) >=
XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION`.
Таким образом, проверяется фактический bind конкретного клиента, а не только
версия, объявленная сервером. Клиенты v1–v4 setter не вызывают. Для v5 отправляется
пустой список возможностей, соответствующий отсутствию maximize/fullscreen.
Проверка global внутри wlroots и остальные assertions сохранены.

**Версия smoke-client по умолчанию осталась 3.** Повышением версии клиента
падение не скрывалось. Параметр `--xdg-version` существует только у тестового
executable, чтобы запускать регрессионную матрицу.

## Аудит version-dependent API

Пороги сверены с установленным xdg-shell XML wayland-protocols 1.50,
сгенерированными protocol headers и заголовками wlroots 0.20.2.

| API/событие или состояние | С какой версии | Использование в compositor |
| --- | --- | --- |
| size, activated, resizing, close | 1 | Используются, доступны старым клиентам |
| tiled states / `set_tiled` | 2 | Setter не вызывается |
| popup reposition | 3 | Listener обрабатывает запросы; старые клиенты их не отправляют |
| configure_bounds / `set_bounds` | 4 | Setter не вызывается |
| wm_capabilities / `set_wm_capabilities` | 5 | Единственный вызов защищён фактической resource version |
| suspended / `set_suspended` | 6 | Setter не вызывается |
| constrained / `set_constrained` | 7 | Setter не вызывается |

Мёртвые wrappers для неиспользуемых API не добавлялись. Клиентские listeners
теперь поддерживают configure_bounds и wm_capabilities и проверяют допустимые
версии полученных событий и enum states. Tiled/suspended modes не реализованы.
Объявление global v5 не означает поддержку состояний v6/v7.

## Регрессионная матрица

| Meson test | Запрошенная версия клиента | Ожидаемый фактический bind |
| --- | --- | --- |
| headless-paired-v1 | 1 | 1 |
| headless-paired-v2 | 2 | 2 |
| headless-paired (исходный тест) | 3 | 3 |
| headless-paired-v4 | 4 | 4 |
| headless-paired-v5 | 5 | 5 |
| headless-paired-v6 | 6 | 5 |
| headless-paired-v7 | 7 | 5 |

Последние два случая проверяют согласование более нового клиента с global v5;
это **не** проверка bound resource v6/v7. Сервер пока объявляет максимум v5.

Каждый случай сохраняет lifecycle/input/popup проверки и сценарий shutdown с
живыми клиентами. Smoke-client печатает `advertised/requested/bound`, проверяет
версии shell/surface/toplevel proxies, отсутствие WM capabilities для v1–v4 и
получение пустого capabilities event до initial configure для v5.

В test harness linker wrapper дополнительно проверяет фактическую resource
version на каждом вызове WM capabilities setter, после чего вызывает **настоящую**
функцию wlroots. Это предотвращает ложное прохождение старых клиентов, если при
ошибочно удалённом guard wlroots просто отфильтрует неподходящее событие.
Production binary не использует wrapper. Никакие asserts или проверки wlroots
не заменены и не отключены.

## Причина задержки headless-smoke

Журнал ручного прогона показывает `TimeoutExpired` не на клиентской фазе,
а на проверке `WLR_RENDERER=rustwood-invalid` до первого запуска клиента.
Тест ошибочно предполагал, что неизвестный renderer обязательно даст exit 1.
В wlroots 0.20.2 неизвестное значение выдаёт диагностическую ошибку, но затем
выбирается fallback renderer. В sandbox запуск заканчивался на запрете сокета,
что маскировало неверное ожидание. Вне sandbox compositor продолжал нормальную
работу до 10-секундного timeout теста. Это отдельная причина, не последствие
падения headless-paired.

Неверное ожидание заменено проверкой успешной fallback-инициализации через
настоящее core в headless lifecycle harness. Она отделена от CPU pixel-checks,
поскольку вне sandbox fallback может выбрать GPU renderer. Обычные пять циклов
рендеринга по-прежнему принудительно используют pixman.

Также усилены ограничения времени и диагностика:

- Smoke-client при отсутствии protocol/control/frame progress завершается через
  watchdog с exit 124 и явным сообщением. Это ошибка, не SKIP.
- В harness ожидание завершения клиента после display teardown ограничено;
  зависший собственный процесс уничтожается и тест считается проваленным.
- Python smoke сохраняет stderr при startup/client timeout, сообщает exit status,
  путь и содержимое compositor log; ожидание после принудительного завершения
  тоже имеет timeout.
- `validate.sh` выводит стадию ошибки, assertion/child stderr из Meson error log,
  путь к сохранённому журналу и `build-*/meson-logs/testlog.txt`, продолжает матрицу
  и возвращает ненулевой код при ошибках. Для успешных запусков видны OK/SKIP counts.

## Результаты здесь

Зависимости: wlroots 0.20.2, wayland-protocols 1.50, Wayland 1.26.0,
xkbcommon 1.13.2; GCC 16.2.1, Clang 23.1.5, Meson 1.12.1, Ninja 1.13.2.

Полный последний прогон: `local/validation/run-moCtkA/`.
Вывод самого validate.sh: `local/phase12-validation-console.txt`.

| Вариант | Полная сборка | Результаты Meson |
| --- | --- | --- |
| GCC Debug | PASS, строгие предупреждения | 3 OK, 8 SKIP, 0 FAIL |
| GCC Release | PASS | 3 OK, 8 SKIP, 0 FAIL |
| Clang Debug | PASS | 3 OK, 8 SKIP, 0 FAIL |
| GCC UBSan | PASS | 3 OK, 8 SKIP, 0 FAIL |
| GCC ASan | PASS | 11 FAIL, ограничения LSan |
| GCC standalone LeakSanitizer | PASS | 11 FAIL, ограничения LSan |

Три выполненных набора: 608 unit checks; headless lifecycle/render/input/output/
signal/spawn проверки, включая renderer fallback; launcher mock/CLI проверки.
Восемь SKIP — семь версионных client cases и native-socket smoke. Причины
не изменились: sandbox запрещает SO_PEERCRED и Unix bind. Клиентские assertions
не переводятся в SKIP: разрешены только прежние проверки конкретного отказа
системной операции. Wire-матрица здесь **не считается пройденной**.

ASan и отдельный LSan по-прежнему завершаются fatal error LeakSanitizer с
диагностикой `does not work under ptrace`. Leak detection не отключена; успешной
ASan/LSan-проверки нет, итоговый `validate.sh` вернул exit 1.

Дополнительно выполнены две отдельные диагностические проверки:

1. Настоящий smoke-client через socketpair к молчащему peer завершился watchdog
   с exit 124 и ожидаемым сообщением. Это проверка обнаружения зависания, не
   успешный Wayland-протокольный обмен.
2. validate.sh запускался с тестовым meson в отдельном временном каталоге PATH,
   намеренно сообщающим assertion failure. Ошибка и пути журналов появились для
   всех шести вариантов, итоговый код — 1. Реальные build directories этот probe
   не менял. После него выполнена настоящая полная матрица выше.

`sh -n`, Python bytecode checks и `git diff --check` прошли. Assertions остаются
включены. Проверка xdg-клиентов и GUI вне sandbox пока остаётся обязательной.

## Проверка вне sandbox

Из обычного терминала, без запуска GUI:

```sh
cd ~/Projects/rustwood-wm
./scripts/validate.sh
```

Для отдельного версионного прогона после сборки:

```sh
meson test -C build-debug --print-errorlogs \
  headless-paired-v1 headless-paired-v2 headless-paired \
  headless-paired-v4 headless-paired-v5 headless-paired-v6 \
  headless-paired-v7 headless-smoke
```

Один изолированный случай, также только headless:

```sh
./build-debug/headless-driver "$PWD/build-debug/smoke-client" 1
./build-debug/headless-driver "$PWD/build-debug/smoke-client" 5
```

При новой ошибке журнал должен содержать фактический bind и исходную assertion,
а не только `TEST FAILED`. До успешного внешнего прогона не объявлять протокольную
регрессию проверенной. Niri, Island, Chroma, пользовательские конфигурации,
службы и системные настройки не изменялись. Интерактивного GUI, установки,
публикации и релиза не выполнялось.
