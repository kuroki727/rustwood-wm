# Pointer axis: точечное исправление и внешний контроль

База: `f60d8de`. Пользовательский внешний прогон: 9 PASS / 11 FAIL / 0 SKIP,
все 11 случаев с устройствами падали на `c.pointer_axes == axes + 1`.

## Локализация

Дефект находится в тестовом генераторе `tests/headless.c`, не в production
forwarding. В установленном wlroots 0.20.2
`/usr/include/wlroots-0.20/wlr/types/wlr_pointer.h` определяет
`WLR_POINTER_AXIS_DISCRETE_STEP` как 120. Поле `delta_discrete` использует
value120 units: один полный шаг колеса — 120, а не 1.

Путь события проверен:

1. Synthetic pointer → `pointer.events.axis` → прикреплённый wlr_cursor.
2. Cursor axis listener Rustwood → `wlr_seat_pointer_notify_axis`, все поля
   передаются без масштабирования и перестановки аргументов.
3. Seat/default grab → wlroots axis conversion → Wayland resource клиента.
4. `wl_pointer.axis` → клиентский callback → `pointer_axes++`.

Проверка реализации установленной `libwlroots-0.20.so` через objdump подтверждает:
для pointer versions ниже 8 ненулевой discrete/value120 накапливается до полного
шага, с делением на 120. При `delta_discrete=1` обычный axis не отправляется.
Это объясняет одинаковый отказ всех тестируемых input cases.

## Минимальное изменение

В первоначальном axis-исправлении заменено значение discrete: `1` →
`WLR_POINTER_AXIS_DISCRETE_STEP`. Production-код не менялся.

Другие поля остаются прежними и проверены: delta=15, vertical orientation,
source=WHEEL, relative_direction=IDENTICAL, timestamp=100 ms. Перед отправкой
драйвер подтверждает pointer focus на нужной toplevel surface и отсутствие grab.
Порядок сохраняется: axis, затем frame. Подтверждение control FD отправляется
после генерации событий; клиент после ACK выполняет прежние Wayland roundtrips.
Синхронизация и ожидания не заменены задержками.

Клиент печатает before/expected/actual counts, pointer version, frame counts,
time/orientation/delta, source/discrete metadata и порядок callbacks. Сохранён
строгий assertion `pointer_axes == axes + 1`. Дополнительно проверяются payload
и порядок axis перед завершающим frame.

Для тестируемых wl_pointer v1/v2/v3 ожидается обычный axis без frame/discrete
metadata. Для v5/v7 ожидаются axis, axis_discrete=1 и frame. Source доступен с v5;
relative-direction событие появляется с v9 и этим клиентам не отправляется.
wl_pointer.axis_value120 существует с v8, но текущая матрица bind-ит максимум v7.
Матрица из 20 тестов, capabilities/hotplug/xdg-shell/focus/stacking/move/resize
проверки не менялись; ослабления assertions или замены настоящего пути событий нет.

## Продолжение: проверка enter/motion/press/release

Пользовательский внешний прогон подтвердил axis: before=0, expected=1, actual=1,
axis_seq=8, frame_seq=9. Затем упал исходный aggregate assertion четырёх pointer
счётчиков. Финальный внешний прогон подтвердил исправление: перед T motion=0,
после T enter=4, motion=1, press=3, release=3 при baseline (3,0,2,2).
Координаты стали (45,46). Все 20 тестов завершились успешно.

Аудит выявил независимый дефект тестового сценария: он не гарантировал обычный
клиентский motion. Все явные вызовы `pointer_motion()` находились внутри
compositor move/resize grabs, где production `pointer_update` обрабатывает
движение сам. Helper `point_at_focus` делал warp и enter/motion с одними и теми
же surface-local координатами. Установленный wlroots сравнивает fixed-point
координаты и подавляет дублирующий motion; это проверено по реализации
`wlr_seat_pointer_send_motion` в установленной библиотеке.

Теперь тот же шаг T, без новой матрицы или control-команд:

- подтверждает focus, отсутствие grab и модификаторов, отсутствие нажатых кнопок;
- генерирует настоящее relative motion (5,6) внутри текущей поверхности;
- генерирует обычные Button1 press/release без Super и без промежуточного
  client-initiated move/resize;
- после них отправляет сохранённые axis=120 и frame.

Это настоящий путь synthetic pointer → cursor → Rustwood → seat → protocol,
без прямой подстановки клиентских счётчиков. Клиент требует увеличения motion,
ровно +1 press и +1 release после T; исходный aggregate assertion не удалён.
Диагностика драйвера выводит grab/modifiers/focus и глобальные/local координаты.
Перехваченные Super+mouse события не считаются обязательными клиентскими кликами.
Production-код не менялся.

## Аудит оставшихся ожиданий перед новым внешним прогоном

- Enter обусловлен входом в поверхность; повторная установка того же focus не
  обязана увеличивать счётчик. Сохраняется требование хотя бы одного enter за
  сценарий, а не вымышленного enter на каждую команду.
- `P/V` и `P/W` продолжают проверять client-initiated grabs и реальные serial.
  Их release идёт через grab path; обычная доставка клика теперь проверяется
  отдельно в T. Лишний release в I не используется как ожидаемое событие клиента.
- Baseline счётчиков снимается после ACK и roundtrips шага I. ACK шага T идёт
  после генерации событий, а клиент перед проверками выполняет прежние три
  roundtrip. Никакие ожидания не заменены sleep.
- Motion (5,6) остаётся внутри geometry текущего окна. Проверяются фактические
  cursor coordinates и сохранение pointer focus; source/delta/time axis прежние.
- Frame проверяется только начиная с wl_pointer v5; source/discrete metadata
  также недоступны старым pointer версиям. Сохранены axis count/payload/order
  assertions и все capabilities/hotplug/version cases.
- Popup map/destroy, повторный map/unmap и close сохраняют свои roundtrips и
  проверки. No-input ветка не выдаёт mouse requests без input capability.
- D/E намеренно уничтожает окно во время WM grab и поглощает его release;
  E снимает Super до следующей итерации. Эти события не добавляются к ожидаемым
  обычным press/release. Последующий close не означает синхронное уничтожение:
  сначала проверяется close callback, затем клиент уничтожает окно.
- В shutdown-with-live-client сценарии disconnect ожидается намеренно; локальные
  proxies освобождаются version-aware, без успешного flush на закрытый display.

Других доказанных дефектов production или оставшихся ожиданий по ревью не найдено.
После аудита кандидат прошёл весь внешний Debug-набор из 20 тестов.

## Выполнено здесь

- GCC Debug: исправленный клиент и harness собраны со строгими предупреждениями.
- Точечный headless-paired: существующий SKIP из-за запрета SO_PEERCRED sandbox;
  успешным внешним подтверждением это не считается.
- GCC Release, Clang Debug, GCC UBSan: сборки успешны; unit, headless-lifecycle
  и nested-launcher — 3 PASS для каждого варианта.
- `git diff --check` проходит.

## Внешний gate — пройден

Пользователь подтвердил **20 PASS / 0 FAIL / 0 SKIP вне sandbox**. Результат
сверен с доступным Meson-журналом, сохранена локальная копия и контрольная сумма.
Полная сводка по каждому тесту — в [отчёте внешней проверки](external-debug-validation.md).
Проверенные исправления тестового сценария сохраняются вместе с этим отчётом;
production не менялся.

Воспроизведение того же набора:

```sh
cd ~/Projects/rustwood-wm
meson test -C build-debug --print-errorlogs --num-processes 1
```

Полная матрица компиляторов и sanitizer builds, запускать из обычного терминала:

```sh
./scripts/validate.sh
```

Она требует отдельного успешного результата: Debug 20/20 не заменяет ASan/LSan
или ручную GUI-проверку. Команды первого nested-запуска и завершения приведены в
[manual-testing.md](manual-testing.md). Niri, Island, Chroma и системные настройки
не изменялись; GUI агентом не запускался.
