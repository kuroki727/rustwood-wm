# Seat capabilities fix

База: `022d069`, ветка `develop/compositor-foundation`.
Пользовательский прогон вне sandbox дал 10 PASS, 1 FAIL, 0 SKIP: все случаи
совместимости xdg-shell пройдены. Единственная ошибка находилась в native
headless-smoke, где устройств ввода нет. Последующий кандидат прошёл все 20 тестов вне sandbox после исправлений
тестовых pointer-событий; см. [актуальную внешнюю сводку](external-debug-validation.md).
Ниже сохранён исторический результат sandbox-прогона.

## Причина и исправление клиента

Smoke-client безусловно вызывал `wl_seat_get_pointer` после registry roundtrip.
Он не слушал `wl_seat.capabilities`, поэтому запрашивал pointer даже у свежего
seat с capabilities=0. wlroots правомерно отклонял запрос:
`wl_seat.get_pointer called when no pointer capability has existed`.

Теперь клиент устанавливает seat listener сразу после bind. Только callback
capabilities создаёт `wl_pointer` и `wl_keyboard`, независимо по каждому биту.
При исчезновении capability соответствующий proxy освобождается и обнуляется;
при возвращении capability создаётся новый proxy с listeners. Проверка
`capabilities_seen` отличает реально полученный ноль от отсутствующего события.
Клиент закрывает полученные keyboard keymap FD; listeners покрывают keymap,
enter/leave, key, modifiers/repeat и pointer enter/leave/motion/button/axis/frame.

Освобождение выбирается по версии **соответствующего bound proxy**:

| Объект | Поддержка release | Для более старого объекта |
| --- | --- | --- |
| wl_pointer | с v3, WL_POINTER_RELEASE_SINCE_VERSION | wl_pointer_destroy локально |
| wl_keyboard | с v3, WL_KEYBOARD_RELEASE_SINCE_VERSION | wl_keyboard_destroy локально |
| wl_seat | с v5, WL_SEAT_RELEASE_SINCE_VERSION | wl_seat_destroy локально |

В старых протоколах release request не существует; оставшиеся server resources
принадлежат соединению и очищаются при disconnect. Неподдерживаемые запросы не
отправляются. В конце клиент сначала освобождает input proxies, затем seat.
Тестовый seat по умолчанию bind-ится на v7, отдельные случаи используют v1/v2/v3/v5.
Это не изменение версии xdg-shell: прежний default v3 и его матрица сохранены.

## Исправление production-сервера

Предыдущий helper объявлял pointer capability безусловно при каждом изменении
ввода, включая подключение одной клавиатуры. Первоначальный headless seat
оставался нулевым, поэтому ошибка native клиента проявлялась именно там.
Безусловный pointer bit удалён.

Capabilities теперь вычисляются из двух списков **реальных подключённых**
устройств. Для указателя добавлен небольшой wrapper с device-destroy listener,
чтобы убрать его из учёта при отключении. wlroots остаётся владельцем устройства.
Ни одного фиктивного устройства или capability ради теста не создаётся.

Проверяемые переходы:

- Нет устройств → 0.
- Только keyboard → KEYBOARD, без POINTER.
- Только pointer → POINTER, без KEYBOARD.
- Оба типа → POINTER | KEYBOARD.
- Удалён один из нескольких однотипных устройств → соответствующий bit остаётся.
- Удалено последнее устройство типа → bit исчезает.

При удалении последнего указателя сбрасываются compositor grab, consumed buttons
и pointer focus. При удалении активной клавиатуры seat отсоединяется от неё;
если осталась другая, она становится активной. Wrapper подписки снимаются до
освобождения wrapper; списки очищаются при backend teardown.

Рабочая xdg-shell compatibility логика, wm_capabilities guard, advertised v5,
поддержка старых версий и test wrapper из предыдущего коммита не менялись.
Новых пользовательских возможностей нет.

## Разделение тестов

**Native headless-smoke** запускает клиент с явным `--no-input`. Он получает
нулевые capabilities, не запрашивает pointer/keyboard, выполняет map/unmap/remap,
popup и destroy, затем отключается. Harness убеждается, что compositor после
отключения клиента ещё работает, отправляет SIGINT/SIGTERM, проверяет exit 0 и
удаление socket/lock. Проблемный сценарий сохранён, а не заменён фиктивным вводом.

**Paired no-input**: `headless-no-input` и варианты `-seat1/-seat2/-seat3/-seat5`
используют новый seat, которому за весь сценарий не добавляются устройства.
Проверяются capabilities=0, отсутствие input proxies, xdg activation/stacking,
popup и teardown, в том числе shutdown с живыми окнами/попапом. Протокольные
move/resize requests из этого режима исключены как операции без input serial.
Их проверки полностью сохранены в отдельном интерактивном наборе.

**Paired input**: существующие семь xdg-version cases используют seat v7.
Добавлены `headless-input-seat1/2/3/5`, чтобы проверить обе стороны release
порогов. Только эти сценарии получают настоящие synthetic wlroots input devices
через production handlers. Capabilities устанавливаются сервером из устройств,
не тестом напрямую. Дополнительно выполняются:

1. pointer удаляется → остаётся keyboard, клиент освобождает pointer;
2. keyboard удаляется → capabilities=0, input proxies отсутствуют;
3. pointer возвращается → создаётся только pointer;
4. keyboard возвращается → оба proxy снова присутствуют.

После переходов продолжаются Super+mouse move/resize, min/max resize,
client-initiated операции с настоящим serial, отказ неверным serial, focus,
stacking, уничтожение окна в grab и xdg close. Проверяются реальные keyboard
enter/focus и key press/release, pointer enter/motion/button press/release,
scroll axis и frame для версий, где frame существует. Shutdown с живым клиентом
остаётся отдельным проходом каждого paired case. После server_finish проверяются
пустые view/input списки; ожидание дочернего клиента остаётся ограниченным.

**Доступный без клиентов headless lifecycle** дополнительно проверяет каждую
серверную capability transition напрямую на настоящем core, включая два pointer
и два keyboard устройства и сохранение capability после удаления одного из них.
Это позволяет проверить учёт устройств даже при запрете Wayland-соединений.

## Результаты текущего запуска

Последний полный прогон: `local/validation/run-K7HtoT/`.
Консоль validate.sh: `local/seat-validation-console.txt`.
Использованы wlroots 0.20.2 и существующие системные зависимости.

| Вариант | Полная сборка | Meson |
| --- | --- | --- |
| GCC Debug | PASS | 3 OK, 17 SKIP, 0 FAIL |
| GCC Release | PASS | 3 OK, 17 SKIP, 0 FAIL |
| Clang Debug | PASS | 3 OK, 17 SKIP, 0 FAIL |
| GCC UBSan | PASS | 3 OK, 17 SKIP, 0 FAIL |
| GCC ASan | PASS | 20 FAIL, fatal error LSan |
| GCC standalone LeakSanitizer | PASS | 20 FAIL, fatal error LSan |

Выполнены 608 unit checks; headless init/render/output/input/signal/spawn циклы,
включая новые серверные capability assertions; launcher mock/CLI проверки.
Компиляторные предупреждения не отключались. `sh -n`, Python bytecode checks и
`git diff --check` прошли.

Семнадцать SKIP — шестнадцать paired real-client cases и native socket smoke.
Sandbox по-прежнему запрещает SO_PEERCRED и Unix bind. Новая client-side seat
логика, wire hotplug и native disconnect/shutdown здесь **не объявляются
проверенными**. Причина ошибок sanitizer та же: LeakSanitizer fatal error с
диагностикой про ptrace. Leak detection не отключена, ASan/LSan не считаются
успешными; validate.sh завершился exit 1. Assertions и протокольные проверки
сохранены. Отказы protocol assertions не переводятся в SKIP.

## Повторная проверка вне sandbox

В обычном терминале, только неинтерактивные headless-тесты:

```sh
cd ~/Projects/rustwood-wm
./scripts/validate.sh
```

После сборки весь Debug-набор из 20 тестов:

```sh
meson test -C build-debug --print-errorlogs
```

Изолированная проверка исходной ошибки и новых seat-регрессий:

```sh
meson test -C build-debug --print-errorlogs \
  headless-smoke headless-no-input \
  headless-no-input-seat1 headless-no-input-seat2 \
  headless-no-input-seat3 headless-no-input-seat5 \
  headless-input-seat1 headless-input-seat2 \
  headless-input-seat3 headless-input-seat5 headless-paired
```

Точечный запуск без устройств и с hotplug старого seat:

```sh
./build-debug/headless-driver "$PWD/build-debug/smoke-client" --no-input
./build-debug/headless-driver "$PWD/build-debug/smoke-client" --seat-version 1
```

Niri, Island, Chroma, службы, автозагрузка и пользовательские настройки не
изменялись. GUI и DRM session не запускались. Установки, публикации и релиза нет.
