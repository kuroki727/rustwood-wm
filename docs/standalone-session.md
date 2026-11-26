# Самостоятельная сессия Rustwood WM

> Historical implementation-stage record. For initial public snapshot results and
> subsequent user DRM/SDDM acceptance, see [publication validation](publication-validation.md).

Реализация подготовлена для первого ручного испытания. Автоматические тесты
проверяют headless, протоколы и установку в staging; они **не подтверждают работу
DRM-сессии на оборудовании**. Системная установка и вход через SDDM агентом не
выполнялись. Текущая сессия, настройки Niri и SDDM не изменялись.

## Аудит

Исходная база — C17, Meson, wlroots 0.20.2, TOML (tomlc99); название проекта не
означает наличие Rust/Cargo. Исследованы README, архитектура, тесты, исходники и
последние коммиты вплоть до `90968e1` (исправление синтетического ввода и внешний
прогон 20 тестов). Рабочее дерево перед изменениями было чистым.

`/etc/systemd/system/display-manager.service` ссылается на
`/usr/lib/systemd/system/sddm.service`: менеджер входа — **SDDM**. Его штатный
`/usr/lib/sddm/sddm.conf.d/default.conf` содержит Wayland SessionDir
`/usr/local/share/wayland-sessions,/usr/share/wayland-sessions` и
SessionCommand `/usr/share/sddm/scripts/wayland-session`. X11 у самого greeter не
мешает выбору Wayland-сессии. В каталоге сессий уже есть `niri.desktop`.
Запрос systemctl из песочницы запрещён, поэтому состояние службы не выдаётся за
проверенное через D-Bus.

Установленная wlroots имеет DRM, session, libinput, GLES2/Vulkan и GBM;
динамически связана с libseat 0.9.3, libinput 1.32.0, libdrm и udev. В sysfs
видны Intel GPU (`0000:00:02.0`), eDP/DP/HDMI; в песочнице отсутствует `/dev/dri`.
Доступ к реальному seat, DRM master, переключение VT и восстановление GPU после
возврата ещё требуют ручного испытания.

Базовые GPU/backend/allocator/scene/output, клавиатуры/мышь, floating, фокус,
перемещение/resize, сигналы и teardown уже существовали и сохранены.
Lua в исходном проекте ещё не реализован: TOML остаётся текущей конфигурацией,
будущий Lua должен вызывать существующий интерфейс действий. Island и Chroma
не запускаются и не требуются.

## Что добавлено

- `wlr_backend_autocreate` возвращает session; wlroots/libseat управляют доступом
  к GPU/input и состоянием VT, без ручного открытия устройств и новых привилегий.
- Ctrl+Alt+F1…F12 вызывает `wlr_session_change_vt` только при физическом seat.
  При неактивном seat compositor не делает frame commit, после активации запрашивает
  новый кадр. Session/backend/GPU/output/ошибки дочерних приложений журналируются.
- Мониторы используют preferred mode и автоматическую раскладку wlroots;
  включение выводит геометрию в журнал, восстанавливает курсор и запрашивает кадр.
  Физическая сессия без включённого монитора завершается с диагностикой.
- Пустой тёмный рабочий стол; терминал и остальные компоненты не автозапускаются.
  Для floating-окон добавлены двухпиксельные границы: охристая активная, серая неактивная.
- Layer-shell v4: четыре слоя, anchors/margins, exclusive zones между layer-поверхностями,
  exclusive/on-demand keyboard focus, восстановление фокуса, закрытие роли при удалении
  её монитора, базовое размещение popup. Fuzzel использует этот протокол.
- Super+D вызывает `spawn_launcher`, по умолчанию `general.launcher = "fuzzel"`.
  Терминал — `general.terminal = "kitty"`. Это имена executable без shell/аргументов;
  для аргументов нужен собственный wrapper. Остальные привязки сохранены.
- Launcher фиксирует `WLR_BACKENDS=drm,libinput`, проверяет runtime directory,
  отказывается от root и унаследованного графического display, удаляет переменные
  родительских compositor и WLR overrides, сохраняет seat/VT/PAM окружение.
- Отдельный `dbus-run-session` изолирует активацию приложений от Niri. После создания
  Wayland-сокета compositor публикует display и XDG-переменные только в эту шину.
  Общий systemd user manager не изменяется.

При выходе закрываются Wayland-клиенты, backend, графические ресурсы и display;
wlroots освобождает устройства/VT. Завершается процесс сессии, SDDM возвращает greeter.
Это предусмотренный путь; возврат на реальном оборудовании ещё не испытан.

## Установка

Требуются установленная wlroots 0.20.x со session/DRM/libinput/GBM, Python 3,
D-Bus tools, `desktop-file-validate` (Arch: `desktop-file-utils`), Kitty и Fuzzel.
Установщик зависимости не ставит и ничего не собирает от root.

```sh
cd ~/Projects/rustwood-wm
meson compile -C build-release
./build-release/rustwood-wm --check-config
# Выполнять после осознанного решения установить сессию:
sudo ./scripts/install-session.sh
```

Для новой рабочей копии перед сборкой: `meson setup build-release --buildtype=release`.
По умолчанию установщик проверяет release buildtype по метаданным Meson.
`--binary /absolute/path/rustwood-wm` позволяет выбрать другую готовую сборку явно.

Устанавливаются только:

| Путь | Назначение |
| --- | --- |
| `/usr/local/libexec/rustwood-wm` | копия release ELF, 0755 |
| `/usr/local/bin/rustwood-session` | launcher, 0755 |
| `/usr/share/wayland-sessions/rustwood-wm.desktop` | Rustwood WM, 0644 |
| `/usr/local/share/rustwood-wm/session-files.json` | SHA-256 manifest, 0644 |

Desktop entry использует абсолютный Exec/TryExec. Для работы установленной сессии
каталог сборки не нужен. Установщик проверяет ELF, запускает только `--check-config`,
валидирует desktop entry до записи. Повторная установка обновляет принадлежащие
Rustwood файлы; чужие/изменённые файлы и symlink-пути отклоняются до записи.
Замена каждого файла атомарна; при обычном исключении восстанавливаются предыдущие
файлы. Это не транзакция с защитой от отключения питания в середине установки.

Без root и без системных изменений можно проверить staging:

```sh
./scripts/install-session.sh --destdir "$PWD/local/session-stage"
./scripts/uninstall-session.sh --destdir "$PWD/local/session-stage"
```

Конфигурация пользователя не заменяется. При её отсутствии работают встроенные
значения. При необходимости вручную перенесите настройки из `config/default.toml`
в `~/.config/rustwood-wm/config.toml`. Явная таблица `[keybindings]` **заменяет все**
встроенные привязки; в старый пользовательский файл нужно добавить Super+D самостоятельно.

## Первый вход и ручная приёмка

1. Сохраните работу и самостоятельно выйдите из Niri. Не запускайте DRM-композитор
   из терминала внутри работающего графического окружения.
2. В SDDM выберите **Rustwood WM**, авторизуйтесь. Перезапускать SDDM не требуется.
3. Проверьте пустой тёмный фон, видимый движущийся курсор, клавиатуру, мышь,
   физический клик и прокрутку тачпада. Tap-to-click зависит от настроек libinput;
   отдельной настройки tapping пока нет.
4. Super+Return — Kitty; откройте несколько окон. Клик — фокус/поднятие,
   Super+Tab — следующий фокус. Сравните активные и неактивные границы.
5. Super+Button1 — перемещение; Super+Button3 — resize справа/снизу.
   Super+Q отправляет активному приложению запрос закрытия.
6. Super+D — Fuzzel; проверьте ввод, Esc, повторный запуск, запуск Kitty через него
   и восстановление фокуса. Открытие приложения не должно запускать его в Niri.
7. Проверьте Ctrl+Alt+F3 и возврат на VT сессии; номер зависит от SDDM, не фиксирован.
   Затем проверьте второй монитор, hotplug и восстановление изображения/курсора.
8. Super+Shift+Q — выход. Подтвердите возврат SDDM и возможность снова войти в Niri.

Для диагностики из отдельного **свежего текстового PAM/logind login**, когда Niri уже
завершён, можно выполнить от обычного пользователя:

```sh
/usr/local/bin/rustwood-session --debug
```

Это ручной DRM-запуск на VT этой текстовой сессии, без sudo, без unset переменных
текущего рабочего стола и без принудительного назначения другого seat/VT.
После выхода он возвращает текстовую оболочку; вход через SDDM проверяется отдельно.

Журнал каждого запуска:
`$XDG_STATE_HOME/rustwood-wm/session-*/session.log`, по умолчанию
`~/.local/state/rustwood-wm/session-*/session.log`. До открытия журнала ошибки
выводятся в stderr SDDM; после — в session.log. Ошибочный config, отсутствие binary,
D-Bus, GPU/seat/mode сопровождаются ненулевым кодом или сообщением в журнале.
Неуспешный запуск Kitty/Fuzzel не завершает compositor.

## Восстановление через TTY и удаление

Переключитесь Ctrl+Alt+F3 (или другую свободную VT), войдите под своим пользователем.
Найдите **только процесс Rustwood**, проверьте его команду и завершите конкретный PID:

```sh
pgrep -a -u "$USER" -x rustwood-wm
# Замените 12345 на проверенный PID из предыдущего вывода:
kill -TERM 12345
```

Если он завис и TERM не помогает, после повторной проверки PID допустим
`kill -KILL 12345`; logind освободит устройства после закрытия процесса.
Не используйте killall compositor, перезапуск display-manager или завершение Niri.
Вернитесь на VT SDDM и выберите Niri. Номер VT можно посмотреть через `loginctl list-sessions`
и `loginctl show-session ID -p VTNr -p Type -p Name` из обычного TTY.

Посмотрите сохранённый журнал. Ошибочную пользовательскую конфигурацию можно
переименовать для следующего запуска. Для отката регистрации сессии:

```sh
cd ~/Projects/rustwood-wm
sudo ./scripts/uninstall-session.sh
```

Удаляются только три файла из manifest и сам manifest. Повторное удаление безопасно.
Чужие/изменённые файлы отклоняются; сначала проверьте их вручную и верните известное
содержимое, если хотите удалить штатным скриптом. Каталоги, конфигурация пользователя,
журналы, Niri и остальные сессии сохраняются. Для удаления нужна рабочая копия скрипта;
не удаляйте проект до отката или сохраните `uninstall-session.sh` вместе с `session_files.py`.

## Границы реализации

DRM/KMS modesetting, libseat/logind, физический libinput, hardware/software cursor,
VT suspend/resume, реальный Fuzzel/Kitty и выход к SDDM требуют перечисленной ручной
приёмки. Headless это не заменяет. Пока нет UI настройки мониторов/масштаба,
восстановления после потери GPU, полноценного управления питанием/suspend,
XWayland, lock screen, workspaces, drag-and-drop, Lua/IPC и portal-интеграции.
Exclusive zones раскладывают layer-поверхности; floating-окна пока могут перекрывать
зарезервированное панелью пространство. Popup layer-shell имеет базовое дерево без
полной политики unconstrain/seat grabs. Отдельная D-Bus-шина не настраивает systemd
user services: активация приложений через общий user manager/порталы может требовать
будущей отдельной интеграции. Общая пользовательская конфигурация Fuzzel/Kitty
сохраняется и может влиять на их поведение.
