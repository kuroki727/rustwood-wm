# Успешный внешний прогон Debug

Пользователь подтвердил запуск вне sandbox. Журнал дополнительно прочитан из
`build-debug/meson-logs/testlog.txt`: все 20 записей имеют `exit status 0`.

Команда воспроизведения:

```sh
meson test -C build-debug --print-errorlogs --num-processes 1
```

Время в заголовке Meson: `2026-11-25T15:04:35.163311`.

Локальная копия полного журнала (ignored): `local/validation/external-debug-2026-11-25T15-04-35.163311/testlog.txt`.

SHA-256 исходного журнала: `338c4b221af46ba18b50df79901d14c964ed2899bb4538e98a02bc91c3cdde0a`.

В этот отчёт включена только сводка; унаследованное окружение из полного
журнала не копируется в Git.

| Тест | Время | Результат |
| --- | --- | --- |
| headless-paired | 0.41s | PASS |
| headless-paired-v1 | 0.42s | PASS |
| headless-paired-v2 | 0.42s | PASS |
| headless-lifecycle | 0.81s | PASS |
| headless-paired-v4 | 0.40s | PASS |
| headless-paired-v5 | 0.41s | PASS |
| headless-paired-v6 | 0.41s | PASS |
| headless-paired-v7 | 0.40s | PASS |
| headless-no-input | 0.40s | PASS |
| headless-no-input-seat1 | 0.40s | PASS |
| headless-input-seat1 | 0.40s | PASS |
| headless-no-input-seat2 | 0.40s | PASS |
| headless-no-input-seat3 | 0.40s | PASS |
| headless-input-seat3 | 0.40s | PASS |
| headless-input-seat2 | 0.43s | PASS |
| nested-launcher | 0.35s | PASS |
| headless-no-input-seat5 | 0.40s | PASS |
| headless-input-seat5 | 0.40s | PASS |
| unit | 0.34s | PASS |
| headless-smoke | 2.25s | PASS |

**Итог: 20 PASS / 0 FAIL / 0 SKIP.** Число успешно завершившихся тестов
совпадает с полным существующим набором; пропущенных тестов нет.

Пример фактической диагностики первого интерактивного прохода:

```text
client pointer: enter=4 motion=1 press=3 release=3; before=(3,0,2,2) expected=(enter>=1,motion>0,press=3,release=3) local=(45.0,46.0)
client axis: pointer=v7 before=0 expected=1 actual=1 frames=5->8 time=100 orientation=0 delta=15.0 source_events=1 source=0 discrete_events=1 discrete=1 axis_seq=8 frame_seq=9
```

Axis, обычные pointer motion/buttons и завершение paired-сценария подтверждены
внешним исполнением. Этот результат относится к Debug-набору; он не доказывает
прохождение ASan/LSan или интерактивного nested GUI. В sandbox эти проверки
по-прежнему имеют ограничения, описанные в предыдущих отчётах.
