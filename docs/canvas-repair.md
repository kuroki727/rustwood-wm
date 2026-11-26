# Infinite Canvas: диагностика и кандидат исправления — 2026-11-25

> Historical implementation-stage record. For initial public snapshot results and
> subsequent user DRM/SDDM acceptance, see [publication validation](publication-validation.md).

Изменения подготовлены в рабочем дереве и `local/canvas-repair/review/`.
Установленная сессия **не обновлялась**. Niri, SDDM, desktop entry и системный
launcher не изменялись. Повторная ручная приёмка физической DRM-сессии остаётся
обязательной; автоматические проверки её не заменяют.

## Что установлено и что было неисправно

Цепочка запуска:

```
/usr/share/wayland-sessions/rustwood-wm.desktop
  Exec=/usr/local/bin/rustwood-session
  dbus-run-session -- /usr/local/libexec/rustwood-wm
  WLR_BACKENDS=drm,libinput
```

На момент начала проверки SHA-256 установленного бинарника совпадал с прежним
`build-release/rustwood-wm`:
`f6f49d3e2ea918440cc060bff9a551cac7510b678c1632afeee6b4d7ea7b373c`.
Он содержит Infinite Canvas. Версия была `rustwood-wm 0.0.1`: одна версия у
разных реализаций недостаточна для идентификации. Launcher совпадает с исходным
` scripts/rustwood-session` по SHA-256:
`c35850a4dda1f37e95b3d577f969b66a4ee9cbf3ca713ef38552da58b4034533`.
Ownership manifest также соответствует установленному бинарнику.

Последний журнал `~/.local/state/rustwood-wm/session-hay32pv6/session.log`
подтверждает DRM/i915, физический seat через libseat, GLES2/iris, eDP-1
1920×1080 и запуск Kitty. Ошибки portal/Qt в журнале не объясняют команды камеры.
Старый журнал не содержит трассировки команд/модификаторов.

`~/.config/rustwood-wm/config.toml` отсутствует; в проверенном окружении
`XDG_CONFIG_HOME` не установлен. Desktop entry не передаёт `--config`.
Следовательно, при стандартном окружении SDDM использовались **встроенные
привязки**, а не старый пользовательский TOML. Само отсутствие файла не ошибка.
Окружение уже завершённого процесса восстановить нельзя: если PAM задавал другой
`XDG_CONFIG_HOME`, это нужно проверить из новой сессии командой аудита ниже.

Подтверждённые причины несоответствия ожидаемому поведению:

- В старых defaults отсутствовали Alt+Button1 и Alt+Scroll. Pan был назначен
  Super+Button2, zoom — Super+Scroll. Ожидаемые Alt-жесты не могли вызвать камеру.
- Во время pan дополнительные нажатия могли попасть в клиентский seat. Они
  меняли `button_count` и могли мешать последующим командам/захватам. Регрессия
  на исходном поведении падает на `button_count == 0`; после исправления проходит.
  Лог воспроизведения: `local/canvas-repair/red-capture.log`.
- Однотонный фон вообще не имел мировых ориентиров: pan/zoom без окон невозможно
  было визуально оценить.

**Полный отказ прежних Super-команд именно на физическом вводе пока не
воспроизведён.** Нельзя приписывать его старому бинарнику, TOML, libinput или
ошибке проекции без доказательств. Для локализации такого случая теперь есть
трассировка ввода, команд, применённых координат и видимая сетка.

## Ввод, координаты и исправления

Путь физического ввода: backend `drm,libinput` → `backend.events.new_input` →
`input_new()` → keyboard listeners / `wlr_cursor_attach_input_device()` →
`cursor.events.motion/button/axis` → `pointer_update()` / binding lookup →
`camera_action()` или pan grab → `camera_set()` → animation timer →
`camera_refresh()` → projected scene → `wlr_scene_output_commit()`.
Относительное движение использует `wlr_cursor_move`, абсолютное —
`wlr_cursor_warp_absolute`; оба пути заканчиваются одним обработчиком.

Клавиатура вычисляет bindings по layout 0, удаляет Caps/NumLock из маски,
подавляет соответствующие press/release и передаёт команду в `action_run()`.
Pointer bindings разрешаются до отправки клиенту. Pan не зависит от результата
hit-testing: начинается и над окном, и на фоне. Уже начатый клиентский drag или
move/resize окна не перехватывается камерой. Отпускание Alt не обрывает pan:
его завершает отпускание начальной кнопки. Дополнительные кнопки, их поздние
release и axis не попадают клиентам при compositor grab. Pan отменяет Overview.

Мировая позиция окна остаётся в `view.world`; камера её не изменяет.
Проекция использует `screen = (world - camera.origin) * zoom`. Native xdg trees
служат индексом поверхностей; их зеркала получают экранные позиции и размеры.
Размер configure клиента при обычном zoom не меняется. Hit-testing выполняет
обратное преобразование и отдаёт клиенту surface-local координаты. Implicit grab
сохраняет исходную поверхность. Window move/resize делят экранную дельту на zoom.
Layer-shell и курсор остаются в экранных координатах.

Подтверждены реальные пиксели проекции и совпадение hit-testing при zoom
0.1/0.5/1/2/4, больших отрицательных координатах, двух outputs со scale 1/1.5,
popups, слоях и implicit grabs. В этих проверках системной ошибки формулы камеры
не найдено. Добавлены реальные клиентские проверки отсутствия кнопок/scroll во
время pan и move, включая конкурирующие жесты и отпускание модификатора.

Defaults и пример TOML теперь согласованы:

| Привязка | Действие |
| --- | --- |
| Alt+Button1 drag | Pan, в том числе с началом над окном |
| Alt+Scroll | Zoom относительно курсора |
| Super+Button1 / Super+Button3 | Move / resize окна |
| Super+Arrow | Перемещение камеры |
| Super+Tab | Overview |
| Super+0 / Super+Home | Zoom=1 / origin=(0,0) |
| Super+F | Fullscreen активного окна |
| Super+Return / Super+D | Kitty / Fuzzel |
| Super+Q / Super+Shift+Q | Закрыть окно / выйти |

Fullscreen посылает настоящий xdg configure и рекламируется в wm_capabilities.
Проекция fullscreen закреплена в экранных координатах с zoom=1; hit-testing и
popups используют ту же систему. При выходе восстанавливаются прежние мировая
позиция и размер окна. Move/resize fullscreen не запускаются. Изменение layout
обновляет размер либо выводит окно из fullscreen при исчезновении его output.

`[keybindings]` по-прежнему полностью заменяет defaults. При отсутствии pan/zoom
новая сборка предупреждает об этом в журнале. Подготовка обновления переносит
новые обязательные сочетания, сохраняя прочие пользовательские действия и
terminal/launcher/layout. Конфликтующая пользовательская привязка на одном из
запрошенных сочетаний заменяется новым действием; изменения видны в review TOML.

## Диагностика

```toml
[camera]
diagnostics = true
```

`false` выключает сетку, HUD и подробную трассировку. Применение TOML требует
перезапуска сессии; hot reload не добавлялся. Review-конфигурация уже содержит
`diagnostics = true`.

Сетка имеет базовый шаг 100 мировых единиц. Её фаза вычисляется из мирового
начала видимой области, расстояние между точками — `100 * zoom`; размер точки
также меняется с zoom. В далёком Overview точки прореживаются степенями десяти
при сохранении привязки к миру. Это ограничивает объём работы на малых zoom.
HUD каждого output показывает CAMERA X/Y, ZOOM и WINDOW X/Y либо WINDOW NONE.
Он не участвует в hit-testing. Диагностические буферы обновляются при изменении
камеры, активного окна или layout и освобождаются вместе с output/scene.

Журнал `~/.local/state/rustwood-wm/session-*/session.log` содержит:

- исполняемый путь, идентификатор `canvas-repair-1`, путь/источник TOML;
- подключение устройств, keycode и modifiers, pointer button/axis и текущий grab;
- `camera command=<имя>`, dispatch/blocked, pan begin/end;
- current/target origin/zoom и применение через `camera set`.

Аудит из сессии, в обычном терминале:

```sh
cd ~/Projects/rustwood-wm
python3 scripts/audit-canvas-session.py > local/canvas-repair/audit-from-session.json
```

Он читает SHA-256 установленного и release-бинарников, версии, Exec/launcher,
конфиги и доступные `/proc/<pid>/exe`, argv, HOME/XDG_CONFIG_HOME. Файл проверки
этого этапа: `local/canvas-repair/audit.json`.

## Проверки и LSan

| Сборка | Финальный результат |
| --- | --- |
| Debug | 24 PASS, 0 FAIL, 0 SKIP |
| Release | 24 PASS, 0 FAIL, 0 SKIP |
| UBSan | 24 PASS, 0 FAIL, 0 SKIP |
| ASan + LSan | 22 PASS; 2 FAIL из-за воспроизведённых утечек EGL/Mesa |

Это финальные прогоны `meson test`, включая реальные Wayland-клиенты, staging
обновления/отката и пиксельные проверки. Ранние запуски в ограниченной песочнице
имели SKIP на SO_PEERCRED и D-Bus failure; они не засчитывались как PASS.
Журналы: `build-{debug,release,undefined,address}/meson-logs/canvas-repair.txt`.

LSan не отключался и suppression не добавлялся. Обычный pixman lifecycle,
создание/удаление диагностических буферов и клиентские сценарии проходят.
Падают отдельно `headless-renderer-fallback` и `wlroots-renderer-probe`.
**Минимальный reproducer `tests/renderer_probe.c` не линкует Rustwood core,
не создаёт камеру, scene, ввод и клиентов.** Он создаёт/уничтожает только backend,
renderer и display, но показывает те же **165778 байт / 1242 allocations**.
Direct allocations: 368 и 32 байта в `libEGL_mesa.so`; косвенные — Gallium,
через `wlr_egl_create_with_drm_fd` и GLES renderer autocreate.
Это локализует утечку в цепочке wlroots/EGL Mesa при подборе GPU/render device,
а не в новом canvas. Конкретная ошибка внутри зависимостей требует их
инструментированной сборки/символов; в этом этапе она не исправлена.
Системные wlroots/Mesa не менялись. Полный ASan+LSan прогон остаётся FAIL.

Воспроизведение:

```sh
meson test -C build-debug --print-errorlogs
meson test -C build-release --print-errorlogs
meson test -C build-undefined --print-errorlogs
meson test -C build-address --print-errorlogs
meson test -C build-address wlroots-renderer-probe headless-renderer-fallback --print-errorlogs
```

## Замороженный кандидат, установка и откат

Review: `local/canvas-repair/review/`; бинарник `binary`, конфигурация
`config.toml`, manifest и план `plan.json`; предыдущие файлы лежат в `backup/`.
Пользовательского TOML до обновления не было: это записано `before: null`,
поэтому откат удалит созданный TOML и вернёт встроенные defaults.
Резервные копии не перезаписываются. Права владельца системных файлов берутся
в момент применения: UID 65534 в namespace-аудите не переносится на систему.

SHA-256 кандидата:
`180d557fb590ad589ccf95a3e1da593803c27b1f37d41147f69f44cf104e2450`.
SHA-256 плана:
`e92c61be685773f309d4fecc5b65f817ad6adc0acf731a921f53169f1964fff4`.
Версия: `rustwood-wm 0.0.1 canvas-repair-1`.

Nested-проверка из существующей Wayland-сессии, без установки:

```sh
cd ~/Projects/rustwood-wm
RUSTWOOD_BINARY="$PWD/local/canvas-repair/review/binary" \
  python3 scripts/run_nested.py --config "$PWD/local/canvas-repair/review/config.toml" --debug
```

Родительский compositor может перехватывать Super. Физическую приёмку выполняйте
отдельно через SDDM после подтверждённого обновления; настройки Niri не меняйте.

**Следующую команду выполнять только после явного подтверждения пользователя,
после выхода из всех Rustwood-сессий, из TTY или другой сессии:**

```sh
cd ~/Projects/rustwood-wm
sudo python3 scripts/update-canvas-session.py apply \
  --review "$PWD/local/canvas-repair/review" \
  --sha256 e92c61be685773f309d4fecc5b65f817ad6adc0acf731a921f53169f1964fff4
```

Изменяются только `/usr/local/libexec/rustwood-wm`, его ownership manifest и
`~/.config/rustwood-wm/config.toml`. Launcher и SDDM entry сохраняются.
Проверяются SHA плана, всех payload/backup и текущих файлов; запуск при живом
Rustwood запрещён. Ошибка записи откатывает уже изменённые файлы.

Откат после выхода из Rustwood:

```sh
cd ~/Projects/rustwood-wm
sudo python3 scripts/update-canvas-session.py rollback \
  --review "$PWD/local/canvas-repair/review" \
  --sha256 e92c61be685773f309d4fecc5b65f817ad6adc0acf731a921f53169f1964fff4
```

Если после установки вы редактировали TOML, rollback откажется его затирать.
Сначала сохраните изменённый файл отдельно и верните **review-копию** в рабочий
путь, затем повторите rollback. Если менялся бинарник/manifest, сначала выясните
причину расхождения; автоматически перезаписывать их нельзя.

## Ручная приёмка в отдельной DRM-сессии

1. До обновления проверьте доступ в TTY. После подтверждённой установки выберите
   прежнюю Rustwood-сессию в SDDM. Проверьте версию, `/proc` SHA и источник TOML
   через аудит. В журнале должны быть `canvas-repair-1`, `drm,libinput`, физические
   устройства и `diagnostics=1`.
2. Без окон: Alt+Button1 drag в обе стороны. Сетка должна следовать за жестом;
   CAMERA X/Y меняются. Alt+Scroll: расстояние между точками и ZOOM меняются,
   мировая точка под курсором остаётся на месте. Super+Arrow двигает камеру.
   Super+Home даёт X=Y=0, Super+0 — zoom=1.
3. Откройте Kitty через Super+Return. Начните Alt+Button1 **над текстом окна**:
   окно движется на экране вместе с сеткой, его WINDOW X/Y остаются прежними.
   Выделение текста и клиентский drag не должны запускаться. Отпустите Alt до
   кнопки: pan продолжается до release Button1.
4. Во время pan нажмите/отпустите Button3 и прокрутите колесо. Не должно быть
   resize, клиентского клика/scroll или зависшего захвата после release.
   Во время Super+Button1/3 Alt+Scroll не меняет камеру. После жеста обычные
   клики, выделение, scroll и ввод работают.
5. Super+Button1 меняет WINDOW X/Y при неподвижной камере; Super+Button3 меняет
   размер. Повторите при zoom 0.5/1/2, проверьте попадание курсора в текст,
   выделение, меню и popups. Уведите окно далеко, в том числе в отрицательный мир.
6. Откройте ещё два окна. Super+Tab показывает Overview; выбор окна возвращает
   его в рабочий вид. Повторное Super+Tab возвращает сохранённую камеру.
   Super+F включает/выключает fullscreen; ввод и popups попадают в нужное место,
   после выхода сохраняются мировая позиция и прежний размер окна.
7. Super+D, Super+Q, переключение раскладки, VT switch/resume и
   Super+Shift+Q должны продолжать работать. Выход возвращает SDDM.
8. Для проверки без анимации используйте копию review TOML с
   `animations = false` в nested-сессии либо сохраните изменения установленного
   TOML перед откатом. Аналогично проверьте `diagnostics = false`: после
   перезапуска HUD/сетка исчезают, управление сохраняется.

Если камера не реагирует: сопоставьте `input attached`, `input button/axis` и
modifiers (Alt=8, Super=64), затем `camera command`/pan begin, `camera set` и HUD.
Есть input, но нет команды — проверьте TOML/маску; command blocked — захват и
button_count; есть изменённые camera set/HUD, но не меняются пиксели — output
commit/проекция. Сохраните audit и полный журнал именно этой DRM-сессии.
