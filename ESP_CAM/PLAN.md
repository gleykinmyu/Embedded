# ESP_CAM — рабочий план завершения

Единственный документ состояния. При смене контекста продолжать отсюда, полную разведку не повторять.

## 0. Исходное состояние (разведка 2026-12-03, ветка CCAM, коммит 3d2e0ce)

- `api/openapi.yaml` v0.1.0 — валиден (`python tools/validate_api.py`: 83 paths, 88 operations).
- Все операции OpenAPI зарегистрированы (`http_api_register`, `src/http_api.cpp`), методы совпадают с `x-dispatcher`.
  Реализованы только 9: auth ×8 (`src/http_session.cpp`, probe в `http_api.cpp`) и `getStatus` (`src/http_observe.cpp`).
  Остальные ~79 — заглушка `not_ready` → HTTP 500 `internal` "not implemented" (`http_api.cpp:47-49`), без capability-проверок и без обращения к устройству.
- Вся рабочая логика — legacy `GET /api/ptz|cam|net|auth?cmd=…` в `src/http_status.cpp` (1817 строк). UI (`src/www`) работает только через legacy, кроме `GET /api/status`.
- CLI (`src/cli_eth01.cpp`) вызывает `Ph350Ctrl`/`pt()` напрямую, частично дублируя legacy HTTP (home: halt+goHome, preset recall: halt+recall).
- Инфраструктура REST готова: `http_body` (cJSON, 1 KiB, запрет неизвестных и дублирующихся ключей), `http_reply` (envelope, `ccam::Status`→HTTP: Param 400, Nack 409, Io 503, Timeout 504), `http_gate` (caller, caps), `gateMotion` (`include/session_end.hpp`), `DeviceLock`.
- Модель по умолчанию: голова AW-PH350 + камера AK-HC/E650 (`ph350_ctrl.h:205`). PH350: нет `abs_pt`, `pt_pos`, `lens_q` в caps; `requestPosition` у PH350 возвращает фиктивный центр 0x8000 (`libs/ccam/include/devices/models/ph350.hpp:52-68`).
- `libs/ccam` используется только ESP_CAM (CameraPTZ держит свою копию) — правки допустимы, но минимальные.
- Документация протокола: `CameraPTZ/Camera PTZ working/ConvertibleProtocol.pdf` (v3.05).

### Проверки, доступные без оборудования

| Проверка | Команда (из `ESP_CAM`) | Статус |
|---|---|---|
| OpenAPI | `python tools/validate_api.py` | PASS |
| Область DeviceLock | `python tools/test_lock_scope.py` | PASS |
| Прошивка | `& $env:USERPROFILE\.platformio\penv\Scripts\pio.exe run -e esp32_eth01` | SUCCESS (Flash 40.2 %, RAM 5.3 %) |
| Host C++ (`tools/test_motion.cpp`, `tools/test_device_lock.cpp`) | нужен g++/clang++ — **в системе нет** | не запускались |
| HTTP-тесты (`tools/test_http_api.py`) | требуют живое устройство | не запускать |

## 1. Подтверждённые проблемы

| # | Проблема | Где | Серьёзность |
|---|---|---|---|
| P1 | ~79 операций OpenAPI — заглушки 500 | `http_api.cpp` | блокирующая |
| P2 | `MotionCommand` — направления + общая `rate`, хотя `driveAxis` принимает знаковую скорость на ось | openapi `MotionCommand` | контракт |
| P3 | Контракт обещает «pan и tilt применяются вместе»; ESP_CAM шлёт раздельные #P/#T (`movePT`/#PTS не используется) | openapi `/api/motion` | контракт |
| P4 | Ответы записи `Ack.applied: true` выдают отправку UART за применение | openapi `Ack` | семантика |
| P5 | `presets.active` выставляется по факту отправки recall, не по подтверждению | `Ph350Ctrl::noteLatestPreset` | семантика |
| P6 | Статус не показывает командное состояние осей и незавершённую остановку (`StopPending`, global stop open) | `http_observe.cpp` | семантика/безопасность |
| P7 | Raw-кадр головы может запустить #P/#T/#Z/#F мимо `MotionAxes` — движение без watchdog | legacy `http_status.cpp:897`, будущий REST raw | безопасность |
| P8 | `Transport::transact`: таймаут при `got>0` без терминатора → `Ok` (ложный успех на обрезке/мусоре) | `libs/ccam/src/transport.cpp:133-135` | средняя |
| P9 | `head.error_code` всегда null | `http_observe.cpp:311` | низкая |
| P10 | Логика «halt → команда → учёт пресета» размазана по legacy HTTP и CLI | `http_status.cpp`, `cli_eth01.cpp` | дублирование |
| P11 | Межкомандный интервал RS-422 не выдерживается (кроме 100 мс в retry STOP) | транспорт | зависит от железа, проверить на стенде |

Проверено и **не** является дефектом: STOP не проходит через `gateMotion` намеренно — остановка должна быть доступна всегда, в т.ч. при `HaltOpen`; ожидающий конец сессии подбирает watchdog за ≤100 мс. Инверсия применяется ровно один раз (`PtDeviceBase::applyInvert`).

## 2. Изменения контракта

См. раздел «Контрольная точка» в чате; утверждено пользователем 2026-12-03, все пункты выполнены.

| ID | Изменение | Статус |
|---|---|---|
| C1 | `MotionCommand`: `{pan?, tilt?, zoom?, focus?}` — целые −100..+100, 0 = STOP, ≥1 ось, без `rate` | выполнено |
| C2 | `MotionAccepted`: `{axes: {pan?: int, …}, lease_ms: 800, delivery}` вместо `axes[] + rate` | выполнено |
| C3 | Оси передаются последовательно pan→tilt→zoom→focus; убрать обещание совместной передачи; частичный успех — `details.applied_axes`/`failed_axis`, без rollback | выполнено |
| C4 | `Ack.data.applied` → `Ack.data.delivery: transmitted \| acknowledged` | выполнено |
| C5 | `MotionSnapshot` + `axes: {pan,tilt,zoom,focus: idle\|moving\|stop_pending}`, `stop_failed: bool` (командное состояние моста) | выполнено |
| C6 | `PresetSnapshot`: описание `latest`/`active` как «последний отправленный», без изменения имён | выполнено |
| C7 | Raw head: отклонять кадры непрерывного движения (`invalid_parameter`) | выполнено |
| C8 | `head.error_code`: последний прочитанный через `/api/diagnostics/fault`, null если не читался | выполнено |
| C9 | Удаление legacy `/api/ptz|cam|net|auth?cmd=` после перевода UI на REST | выполнено |
| C10 | `info.version` 0.1.0 → 0.2.0; убрать фразу «Firmware … does not implement it yet» | выполнено |

## 3. План реализации (после согласования)

| Шаг | Группа | Исполнитель | Зависит от |
|---|---|---|---|
| S0 | Host-сборка C++ тестов (скрипт `tools/host_tests.ps1`), прогон существующих | implementer | компилятор |
| S1 | OpenAPI: C1–C10 | implementer | согласование |
| S2 | `Ph350Ctrl`: перенести составные операции (home, recall/store/delete preset, setModels, power) из legacy HTTP; CLI на них | implementer-strong | — |
| S3 | REST Motion/Stop/Home/Rate + lease 800 мс + статус осей | implementer-strong | S1, S2 |
| S4 | Aim, Optics, position-control | implementer | S3 (образец) |
| S5 | Presets (+ travel) | implementer | S2, S3 |
| S6 | Limits, Installation | implementer | S3 |
| S7 | Power, Tally, Wireless, Washer, Option, Wiper, Fans | implementer | S3 |
| S8 | Camera catalog, values (NDJSON), identity | implementer-strong | S3 |
| S9 | Camera parameters (27 PUT), menu, keys, OSD | implementer-strong | S8 |
| S10 | Diagnostics + raw protocol (C7) | implementer | S3 |
| S11 | Bridge models, Network | implementer | S2 |
| S12 | P8 transact fix + тест | implementer-strong | S0 |
| S13 | UI → REST; удалить legacy (C9) | implementer-strong | S3–S11 |
| S14 | Регрессия: validate_api, lock scope, host C++, pio build; README | implementer | все |

Перед каждой группой — короткая сверка семантики (scout) и контракта группы.

## 4. Журнал

- 2026-12-03: разведка (4 scout), базовые проверки PASS, план составлен.
- 2026-12-03: пользователь утвердил C1–C10 целиком; legacy удалить после перевода UI; LLVM-MinGW установлен (winget, user scope); PH350 optics оставить false до стенда.
- S0 готов: `tools/host_tests.ps1 [-Firmware]` — единая офлайн-проверка (host C++ + validate_api + lock scope + pio build).
- S1 готов: openapi v0.2.0 (AxisSpeed, MotionAccepted{axes,lease_ms,delivery}, Delivery, AxisCommandState, MotionSnapshot.axes/stop_failed, описания presets/home, raw-фильтр P/T/Z/F/I/PTS/RO, error_code).
- S3 готов: REST motion/stop/home/rate; `http_device.h` (шаблон: require_caller → require_body+parse вне замка → require_*_cap → DeviceLock{admitMotion, op, copy} → http_finish_ok / http_send_device_failure), `http_motion_core.*` (host-тестируемое ядро), `Ph350Ctrl::goHome/copyMotion/publishMotion/saveRate`, `tools/test_http_motion.cpp`. Решение: stop при OTA → 503 ota_busy (OTA не стартует, если halt не прошёл). Gate: OtaBusy→503 ota_busy; HaltOpen/Superseded→503 device_io; StopFailed→код STOP; Denied→401.
- Найден дефект D1: `http_session.cpp` gate_operator/read_object возвращают ESP_OK после отправки 401/403/400 → обработчик продолжает (Bearer меняет TTL, аноним может получить/перевыпустить токен). Исправляется в B1.
- B1 готов: D1 исправлен (`require_operator/require_object`); REST aim/optics/presets (`http_head*`), `Ph350Ctrl::recallPreset/storePreset/deletePreset/setAbsoluteAim`; legacy и CLI на них. PATCH optics останавливает скорость zoom/focus перед абсолютной целью.
- B2 готов: limits, installation (STOP осей с меняющейся инверсией), power, аксессуары, bridge models, network (`http_setup*`).
- C готов: весь `/api/camera/*` (`http_camera*`, 28 PUT одним обработчиком по таблице), NDJSON с чанками вне замка, 503 camera_unavailable при выключенном передатчике.
- D готов: diagnostics, raw protocol, кеш fault → `head.error_code`; фильтр velocity-кадров по буквенному имени склеенного кадра (REST/CLI/legacy; обход `P50` закрыт); диапазоны камеры сужены до драйвера (detail/hd 0..2, ND 0..3, metering area {0,1,5,6,7}) → 400 до шины. Заглушек OpenAPI-операций не осталось.
- Наблюдения для стенда: `master_detail` (total_dtl=false у всех моделей) всегда 403; ND Auto(8) не выставлен; HE130/UE150 synchro/agc_max/genlock в каталоге ccam, но caps=false; `device_rejected` от камеры фактически приходит как `device_timeout` (нет ACK).
- P8 готов: `Transport::transact` — нет терминатора → Timeout, переполнение → Buffer; `IntegratedPtzBase::setPT` считает тишину успехом только при n==0; ответ камеры без ETX → Timeout. Тесты в `test_device_lock`.
- E1 готов (S13, UI): `src/www` целиком на REST через `api()`; удержание — `js/hold.js` (без DOM): `POST /api/motion` сразу и каждые 250 мс, без параллельных запросов, один `POST /api/motion/stop` после последнего motion; release по pointerup/cancel/lostpointercapture/blur/hidden; таймаут запросов удержания 3 с (зависший fetch не блокирует stop). Индикация `motion.axes` и `stop_failed`. `adaptStatus` удалён, `data-cap` — имена контракта. Проверки: `check_ui_api.py` (102 пары method+path, 86/88 операций), `node --check`, `test_ui_hold.mjs` (12 кейсов). Без REST-аналога: кнопка Menu SW (DPG) — скрыта.
- E2 готов (C9): legacy удалён, `http_status.cpp` 1817 → 141 строка (GET `/`, старт сервера, `sessionWatchTask`, `admitMotion`). `check_http_routes.py`: маршруты прошивки = операции OpenAPI + GET `/`. Удалены `api_probe.py`, `raw_status_probe.py`; `test_http_api.py` ждёт 404 на старых путях. Flash 839 088 → 814 420 байт.
- S14: `tools/host_tests.ps1 -Firmware` — ALL PASS (17 проверок: 7 host C++, validate_api, check_http_routes, lock scope, check_ui_api, 4× node --check, test_ui_hold, pio build).

### Стенд 2026-12-03 (192.168.6.220, AW-PH350E + AW-E650E, OTA)

- Инцидент: live `test_http_api.py` сменил пароль и не вернул — прошивка отдавала `{"applied":true}` вместо `Ack{delivery}` (упущено в C4). Исправлено: ответ `delivery: acknowledged`, возврат пароля в тесте по факту 200/обрыва, CLI `passwd reset` (заводской `admin`). Пароль восстановлен.
- Дефекты прошивки, найденные на железе и исправленные: `GET /api/presets/latest` → 500 (строка маршрута вела в not_ready; `check_http_routes` теперь проверяет обработчик каждой строки); каталог камеры вне схемы (`detail`/`nd`/`metering_area` как `dec_u8`) → `choices` + ключи в OpenAPI, `check_samples.py` валидирует ответы render-функций и live-образцы по схемам; NDJSON values обрывался после `start` — повторная проверка caller читала заголовки, которые esp_http_server стирает после первого чанка → caller фиксируется до потока (`HttpCallerPin`), статический чек `test_http_stream_headers`; переполнение стека `pt_health` (3072 Б; пик ~3150 Б: опрос QID + `bus_trace` 192 Б + snprintf) → перезагрузки раз в ~4 мин → стек 6144 (`include/task_stacks.h`), `sess_wd` 4096, в CLI `status` запас стеков/heap/reset reason; 10 мин нагрузки без сброса, запас pt_health ~2.9 КБ; камера на неподдерживаемые запросы отвечает `ER1:OSD`/`ER1:QSA`, парсер брал хвост за значение (20 пунктов OSD E650, genlock) → 409 `device_rejected` / строка ошибки в потоке; UI: Bearer стирается при logout/экране входа, поля Raw PT/Cam пустые по умолчанию (было `O 1` — команда питания).
- Проверено на железе: live `test_http_api.py` 189 PASS / 1 FAIL (Content-Length без тела → RST, 408 в контракте нет) / 4 SKIP; все GET по схеме; values full 30 значений ~5.3 с; Bearer-поток; питание `POST /api/power` → камера доступна (`#GZ` gz--- → gzC63).
- Движение: lease по шине 800–880 мс от `#P/#T/#Z` до STOP `#x50` (без явного stop); удержание 250 мс — макс. интервал ответов 150–220 мс; pan +20 → физически вправо (инверсия pan в установке, применяется один раз); zoom +30 → tele (позиция C63 → D14); tilt −40 вниз / +40 вверх — подтверждено визуально; focus `#F65` → lease-STOP 900 мс; явный STOP посреди движения — все 4 оси за 30 мс; logout во время движения — STOP сразу после logout (~300 мс от старта, не 800); пресет 50 store (`#M50`) → сдвиг → recall (`#R50`) вернул голову (визуально), latest {50, active}, delete (`#C50`); home → halt + `#R01`, `#S` → s01, голова поехала; запись камеры с чтением и возвратом: bars, detail 0→1→0, red gain 2→10→2. UI в браузере: все панели, вход/выход, values, OSD, STOP, bars — без JS-ошибок.
- Лимиты: `/api/limits/{axis}/toggle` и `PUT` давали 404 (в разбор оси шёл весь хвост `tilt_up/toggle`) → исправлено; toggle `#L1` → `l0`/`l1`, PUT при limit_set=false → 403. Ирис manual: запись `ORS:0`+`ORV:xxx` → 504, т. к. следующий set уходил после ACK, не дождавшись эха камеры → `waitWriteComplete` (ACK + эхо = отправленному, `ER*` → 409, пауза 120 мс через транспорт); manual 20000 → чтение 19987, возврат 57655 → 57591.
- Смена моделей (`PUT /api/bridge/models`): модели переключались, но ответ содержал мусор вместо `head`/`camera` (указатели на строки cJSON после `http_body_free`) → браузер не разбирал JSON → ключи берутся из id модели, тест parse→delete→render. Проверено на железе: he130, ue150, ph360+e600, he870, возврат ph350+e650 — status, caps и каталог камеры следуют выбору; неизвестная модель, нет поля, лишнее поле → 400. Смена модели головы сбрасывает известные лимиты в unknown (так задумано).
- Не проверено на железе: удержание кнопок движения в браузере (логика `hold.js` проверена node-тестом и эквивалентом `hw_step hold`), лимиты/инверсия/сеть/модели/смена пароля из UI, OTA во время движения, многочасовая работа. Камера однажды выключилась сама (между 18:13 и 18:17, команды выключения от моста в записанной части лога нет) — причина не установлена.
- Наблюдения: PH350 не отвечает на `#QSV`, `#RER`, `#HS`, `#DS` (504 честный; caps head_version/heater/defroster=true под вопросом); `#O` = p2 при выключенной камере (залипание, известно ccam); esp_http_server однопоточный — пока идёт поток values (~5 с), остальные запросы, включая STOP, ждут (движение всё равно снимает lease-watchdog).

## 5. Отложено (вне текущего объёма)

Panasonic AW IP / ONVIF / VISCA-over-IP совместимость; SSE/подписки; сетевое обнаружение; многоклиентский арбитраж; #PTS (совместная передача pan/tilt) — только после проверки на стенде; RelativeMove (#RPC) и скорость позиционирования (#APS) — только Integrated-головы, без запроса нет.

## 6. Аппаратная приёмка (не выполнялась)

Все тесты — на mock/статике. На стенде проверить: остановку по lease 800 мс; STOP после обрыва сессии; поведение при OTA; межкомандный интервал; ответы PH350 на #GZ/#AXZ; пресеты; камера E650.
Дополнительно: терминаторы ответов головы/камеры после P8 (нет ли ложных Timeout); успевает ли повтор удержания 250 мс на 9600 бод при 2+ осях (lease 800 мс не должен истекать при удержании); направление осей и однократность инверсии; UI в браузере — вход/пароль/TTL/токен, NDJSON значений камеры, OSD, пресеты, лимиты, индикация `stop_failed`; live-прогон `tools/test_http_api.py` против устройства.
