# ESP_CAM — стабилизация и приёмка

## Исходная ревизия

Ветка `CCAM-stabilization` создана от `CCAM` на `f03b903d3c6bc0af3a10bb07fd530423ff78baa4`.
Это HEAD удалённой ветки на момент начала работ. Предыдущий план начинается с исторического состояния `3d2e0ce`. К моменту `f03b903` уже реализованы 88 операций REST API и убраны legacy-маршруты. Стендовые результаты прежнего плана сохранены ниже. SHA фактически загруженной на стенд прошивки в журнале отсутствует.

Исходный прогон на отдельном checkout `f03b903` прошёл семь наборов C++, проверки OpenAPI, маршрутов, блокировок и заголовков потока, UI API, Node.js и 12 JSON-образцов. `tools/check_ui.py` сделал GET страницы и получил 502. Для локальной проверки интерфейса использована сборка страницы через `tools/build_www.py`. Аппаратные тесты, команды устройству и загрузка прошивки исключены из этого прогона.

## Итог программных проверок

**22 проверки прошли.** Восемь наборов C++: device lock/UART, MotionAxes, HTTP Motion, Head, Camera, Setup, Diagnostics и Reply. Дополнительно прошли пять групп тестов auth с моками NVS, 15 сценариев HoldController, обработка NDJSON, проверка собранной страницы, четыре проверки синтаксиса JS, область DeviceLock, заголовки потоков и соответствие UI API. OpenAPI версии 3.1.0 прошёл проверку, все 88 операций найдены в маршрутах, 25 образцов ответов прошли проверку схемы. Транспорт камеры и авторизация также проверены отдельно с ASan/UBSan, без LeakSanitizer.

На Linux семь исходных и восемь итоговых наборов компилировались из тех же списков исходников, что `tools/host_tests.ps1`. cJSON компилировался через `gcc -std=gnu11 -O1 -c`, тесты через `g++ -std=gnu++17 -O1 -Wall -Wextra` с include-каталогами `ESP_CAM/include`, `libs/ccam/include`, `libs/Interfaces` и cJSON. Для HTTP Reply добавлен `tools/mocks/http_reply`. Исполняемые файлы запускались из `ESP_CAM`.

Из `ESP_CAM` дополнительно выполнены:

```text
python3 tools/test_http_auth.py
python3 tools/validate_api.py
python3 tools/check_http_routes.py
python3 tools/test_lock_scope.py
python3 tools/test_http_stream_headers.py
python3 tools/check_ui_api.py
python3 tools/check_ui.py
python3 tools/check_samples.py build/host/samples
node --check src/www/js/hold.js
node --check src/www/js/app.js
node --check src/www/js/osd.js
node --check src/www/js/auth.js
node tools/test_ui_hold.mjs
node tools/test_ui_camera_stream.mjs
```

**Прошивка ESP32 собрана через ESP-IDF 5.3.2, Xtensa GCC 13.2.0 и Ninja.** При установке PlatformIO одно зеркало вернуло HTTP 403. Целевую сборку довели через CMake проекта с тем же SDK, исходниками, `sdkconfig.defaults` и `partitions.csv`. Образ исходной ревизии — 831 616 байт, образ стабилизации — 836 528 байт, свободно 57 % минимального раздела приложения. В рамках проверки ESP32 ничего не записывалось.

```sh
# Из ESP_CAM с IDF_PATH и каталогами Xtensa GCC, CMake и Ninja в PATH.
export IDF_COMPONENT_MANAGER=0
cmake -S . -B /path/to/build -G Ninja -DIDF_TARGET=esp32 \
  -DEXTRA_COMPONENT_DIRS="$PWD/src" -DSDKCONFIG=/path/to/build/sdkconfig \
  -DPYTHON_DEPS_CHECKED=1
cmake --build /path/to/build -j 6
```

## Независимое ревью Composer

Опубликованный SHA `f4c71473d5e94cba41e26896671e4365b611ef8b` имеет то же дерево, что локальный `3e23b423f15e92f541afbf2af9122be27e5f4cde`. SHA изменился при переносе коммитов через API GitHub. База сравнения — `f03b903`.

В ревью обе ревизии собраны через `platformio run -e esp32_eth01`: 831 728 байт на базе и 837 136 байт на итоговом SHA. На Windows прошла 21 из 22 проверок. Единственный отказ возник при передаче JavaScript в Node через cp1251, повтор с `PYTHONUTF8=1` прошёл. Проверка теперь явно передаёт UTF-8.

## Изменения контракта и дополнительные находки

- Network и Bridge Models теперь документируют статусы ошибок STOP. Network описывает, когда настройки сохранены при отказе таймера и когда виден новый адрес.
- OpenAPI описывает поддержку Home по моделям. Enum головы приведён к реализованным драйверам. Raw Camera отражает трёхсимвольный код и ACK для записи и trigger. Каталог ND следует допуску записи. Состав и число маршрутов сохранены.
- В Raw Head обнаружено усечение 17-го символа команды, в Raw Camera — усечение длинного ответа. Форма Raw Head теперь проверяется до UART, ответ Raw Camera помещается целиком в пределах транспортного кадра.
- В старом пути rate, ориентации, лимитов, сетевых настроек и моделей сохранение могло завершиться ошибкой без явного ответа о сбое. Новые коды и правила действующего состояния зафиксированы в контракте.

## Реестр замечаний

Статусы относятся к текущей ветке. FIXED означает, что отдельные пути исправлены, но проверка ещё неполная. VERIFIED означает программную проверку указанным тестом или статической проверкой. HARDWARE_REQUIRED означает, что для вывода нужны измерения или ответы устройства. DEFERRED означает, что требуется решение о контракте или остался самостоятельный объём работы.

| ID | Приоритет | Статус | Проверка, изменение и остаток |
|---|---|---|---|
| T01 | P1 | VERIFIED | Чтение порциями теряло хвост после ACK. Буфер транспорта сохраняет остаток до следующего кадра, независимая транзакция сбрасывает остаток. `transport.cpp`, `test_device_lock`, `test_http_camera`. |
| T02 | P1 | VERIFIED | Типизированный запрос сопоставляет код ответа с каталогом команд. Тестируются отличные ответные коды, чужие и повреждённые кадры. Одинаковый запоздавший код протокол не позволяет однозначно различить. Raw Camera принимает ответ без сопоставления кода с запросом. `camera_device.cpp`, `test_http_camera`. |
| T03 | P1 | VERIFIED | Документированные ER1–ER3 разбираются до декодирования значения. `camera_device.cpp`, `test_http_camera`. |
| T04 | P1 | VERIFIED | Полный ответ вместе с NUL должен помещаться в буфер, иначе Buffer. `camera_device.cpp`, `test_http_camera`. |
| T05 | P1 | VERIFIED | Запрос камеры и его ACK/ответ защищены одним захватом транспорта. `camera_device.cpp`, `transport.cpp`, `test_http_camera`. |
| T06 | P2 | HARDWARE_REQUIRED | UART ждёт первый байт до одного тика при пустом RX. Измерить нагрузку, интервалы чтения и задержку STOP при таймаутах. `rs422_uart.cpp`. |
| M01 | P0 | FIXED + HARDWARE_REQUIRED | Авторизация OTA проходит до захвата режима обслуживания. STOP перед flash, отказ STOP освобождает обслуживание и оставляет повтор watchdog. `ota_espota.cpp`, `ph350_ctrl.cpp`, `test_http_motion` проверяет порядок вызовов, `test_motion` проверяет барьер и повтор. |
| M02 | P0 | FIXED + HARDWARE_REQUIRED | Сетевой PUT проверяет caller под DeviceLock, резервирует обслуживание, требует STOP, сохраняет настройки и ставит проверяемый таймер. При ошибке STOP запись и перезагрузка пропускаются. Ошибка запуска таймера после сохранения возвращает 500, конфигурация ждёт следующего запуска. `http_setup.cpp`, проверка порядка и `test_motion`; фактический таймер, NVS и восстановление связи проверяются на стенде. При отправке ответа дольше 800 мс связь может прерваться до получения JSON. |
| M03 | P0 | FIXED + HARDWARE_REQUIRED | При запуске выбирается сохранённый драйвер, затем передаётся обязательный STOP до старта сервиса. Ошибка сохраняет барьер, watchdog пробует повторить. `ph350_ctrl.cpp`, `main_eth01.cpp`, `test_http_motion`, `test_motion`. |
| M04 | P1 | FIXED + HARDWARE_REQUIRED | Без запуска sess_wd команды движения закрыты. pt_health выполняет диагностический опрос, Lease обрабатывает sess_wd. `http_status.cpp`, `ph350_ctrl.cpp`, тест точек вызова `test_http_motion`; статический тест проверяет точки вызова. Создание задач и минимальный остаток стека обеих задач под нагрузкой требуют проверки на ESP32. |
| M05 | P1 | VERIFIED | Замена истёкшей сессии с оставшейся cookie фиксирует событие завершения. `http_auth.cpp`, `test_http_auth.py`. |
| M06 | P1 | VERIFIED | Флаги и handle health используют атомарные типы, резервирование обслуживания атомарно и выполняется под DeviceLock. `ota_espota.cpp`, `ph350_ctrl.h`, `test_lock_scope.py`. |
| M07 | P1 | VERIFIED | CLI проверяет обслуживание под DeviceLock для power, pos, preset save и STOP. Home, Recall, Raw и скорости используют общий допуск. `cli_eth01.cpp`, `test_motion`, `test_lock_scope.py`. |
| M08 | P1 | HARDWARE_REQUIRED | Из Recall убрана задержка 120 мс под внешним замком. Несколько последовательных UART-обменов остаются, например три банка карты пресетов. Один таймаут RX 350 мс, три дают до 1050 мс ожидания RX плюс TX и планирование. Замерить реальные границы под нагрузкой до решения о дальнейшем дроблении. |
| S01 | P1 | VERIFIED | Статус публикуется компактным снимком без ожидания UART. Имена модели копируются до уничтожения объекта. `ph350_ctrl.cpp`, `http_observe.cpp`, `test_http_motion`. |
| S02 | P1 | VERIFIED | Обычный health polling сохраняет кеш fault. При смене головы кеш сбрасывается. `ph350_ctrl.cpp`, проверка снимка и тесты диагностики. |
| S03 | P1 | VERIFIED | GET latest обновляет наблюдаемый номер, active не возвращается после движения одним чтением. `http_head.cpp`, `test_http_head`. |
| S04 | P1 | VERIFIED | Запись локального состояния и инвалидирование выполняются в контроллере для HTTP и CLI. `ph350_ctrl.cpp`, `test_http_head`, `test_http_motion`. |
| S05 | P1 | VERIFIED | Recall возвращает результат передачи и не трактует немедленный readback как результат физического перемещения. UI отдельно запрашивает latest для подтверждения. `ph350_ctrl.cpp`, `http_head.cpp`, `test_http_head`. |
| S06 | P1 | VERIFIED | Ошибки Recall проходят через штатный envelope. `http_head.cpp`, `test_http_head`, `test_http_reply`. |
| C01 | P1 | VERIFIED | Непрерывность маски проверяется в порядке IPv4 и без signed overflow. `http_setup_core.cpp`, `test_http_setup` проверяет длины префикса и неправильные маски. |
| C02 | P1 | FIXED | Критичные изменения сообщают об ошибках хранилища. Пароль, токен и TTL публикуются после успешной записи. Управляющие настройки, уже изменившие положение или состояние прибора, сохраняют актуальное RAM-состояние при отказе записи. В host-тестах имитируются отказы NVS авторизации. Для лимитов, скорости и Raw Protocol такие тесты ещё нужны. `eth_lan8720.cpp`, `ph350_ctrl.cpp`, `http_auth.cpp`, `http_gate.cpp`, `test_http_auth.py`, `test_http_setup`. |
| C03 | P1 | FIXED | Типизированный результат смены модели различает неподдерживаемую комбинацию, точную ошибку STOP и отказ NVS. При ошибке STOP остаётся старый объект. `ph350_ctrl.cpp`, `http_setup.cpp`, host-проверка модели и ошибок. |
| C04 | P1 | FIXED | Ошибки параметров, сохранения и занятости сети возвращают 400, 500 и 503 соответственно. `eth_lan8720.cpp`, `http_setup.cpp`, `test_http_setup`, `test_http_reply`. |
| C05 | P1 | FIXED | Статус отдаёт работающий адрес из согласованного снимка. Сетевой PUT отдельно отдаёт сохранённую конфигурацию. `eth_lan8720.cpp`, `http_observe.cpp`, `test_http_setup`. |
| C06 | P2 | DEFERRED | Оба существующих варианта, пропуск gateway и 0.0.0.0, сохраняют прежний шлюз при совместимой подсети. Очистка как отдельное действие требует согласования. |
| A01 | P1 | VERIFIED | admitMotion вынесен перед verdictOfGate, код ошибки STOP читается после записи. `http_motion.cpp`, `http_head.cpp`, `test_http_motion`. |
| A02 | P1 | VERIFIED | Допуск шины повторяется под DeviceLock. Setup проверяет capabilities близко к вызову. Камера сверяет epoch. Ответы отправляются после освобождения замка. `http_device.cpp`, `http_head.cpp`, `http_diag.cpp`, `http_setup.cpp`, `http_camera.cpp`, `test_lock_scope.py`. |
| A03 | P1 | VERIFIED | AimReading содержит view, AimTarget остаётся парой pan/tilt. `http_head_core.cpp`, `test_http_head`, `check_samples.py`. |
| A04 | P1 | VERIFIED | Проверка допуска выполнена на границе мутации или обращения к шине. Для NDJSON повторная проверка привязана к исходной cookie или Bearer без чтения уничтоженных заголовков. `http_auth.cpp`, `http_device.cpp`, `test_http_auth.py`, `test_http_stream_headers.py`. |
| A05 | P2 | VERIFIED | Запрос со всеми нулевыми скоростями проходит как STOP при открытом глобальном барьере и сохраняет проверку обслуживания. `http_motion.cpp`, `test_http_motion`. |
| A06 | P1 | VERIFIED | Общее JSON-экранирование обрабатывает управляющие символы, длинный ответ помещается или возвращается Buffer. `http_json.cpp`, `http_diag_core.cpp`, `test_http_diag`. |
| D01 | P1 | VERIFIED | iptz удалён из REST enum, так как контроллер уже не предоставлял отдельную рабочую модель iptz. `openapi.yaml`, `test_http_setup`. |
| D02 | P1 | VERIFIED | OpenAPI фиксирует текущую семантику Home для PH350, HE/UE и неподдерживаемых PH360/650/405. Команды новых моделей не добавлены. `test_http_motion`, `validate_api.py`. |
| D03 | P1 | HARDWARE_REQUIRED | Исторически PH350 вернул zoom DAC и исполнил команды скорости. Этого недостаточно, чтобы включить весь набор lens_q. Проверить #AXZ/#AXF/#AXI и #GZ/#GF/#GI по отдельности. |
| D04 | P1 | HARDWARE_REQUIRED | Стенд отмечал таймауты запросов версии, fault, heater и defroster. Проверить команды на нужных вариантах PH350 и только затем корректировать флаги. |
| D05 | P2 | HARDWARE_REQUIRED | Общая OSD-таблица может содержать неподдерживаемые моделью или режимом пункты. Нужна матрица доступности по реальным моделям и режимам. |
| D06 | P2 | VERIFIED | Каталог и валидация ND используют одинаковые варианты, тесты проверяют соответствие заявленным возможностям. `http_camera_core.cpp`, `test_http_camera`. |
| H01 | P1 | VERIFIED | Чтение и запись auth-данных последовательно защищены mutex. `http_auth.cpp`, `test_http_auth.py`. |
| H02 | P1 | VERIFIED | Неуспешная запись/commit credentials не заменяет активные credentials в RAM. `http_auth.cpp`, `test_http_auth.py` с отказами. |
| H03 | P1 | VERIFIED | Привязка сессии и Bearer проверяет представленный секрет под той же блокировкой, под которой копирует его. `http_auth.cpp`, `test_http_auth.py`. |
| H04 | P1 | VERIFIED | При отказе mutex auth закрывается, HTTP не запускается и движения через общий допуск закрыты. `http_auth.cpp`, `http_status.cpp`, `test_http_auth.py`. |
| R01 | P1 | VERIFIED | Raw camera schema и парсер допускают трёхсимвольный код, соответствующий драйверу. `openapi.yaml`, `test_http_diag`. |
| R02 | P1 | VERIFIED | Контракт поясняет ACK/данные для write, trigger и query. Буфер raw сохраняет полный допустимый ответ. `http_diag.cpp`, `test_http_diag`. |
| R03 | P2 | VERIFIED | CLI и HTTP используют одну проверку формы кадра. `cli_eth01.cpp`, `http_diag_core.cpp`, `test_http_diag`. |
| U01 | P1 | HARDWARE_REQUIRED | Один синхронный esp_http_server задерживает явный STOP при обработке длинного NDJSON/тела. Watchdog работает в отдельной задаче и зависит от DeviceLock. Измерить задержки, затем согласовать изменения dispatch при необходимости. |
| U02 | P1 | HARDWARE_REQUIRED | По таймауту клиент завершает удержание и запрашивает STOP. Отмена fetch не отменяет исполняемый запрос. Перекрёстный порядок запросов на отдельных соединениях проверить на стенде. `test_ui_hold.mjs`. |
| U03 | P1 | VERIFIED | Ожидающий STOP выполняется до нового удержания. После отказа STOP следующая попытка движения сначала повторяет STOP. `hold.js`, `test_ui_hold.mjs`. |
| U04 | P2 | VERIFIED | Обработка NDJSON различает целый, неполный, повреждённый и отменённый поток. `app.js`, `test_ui_camera_stream.mjs`. |
| Q01 | P1 | VERIFIED | JSON Schema разрешает ссылки без ослабления повторных схем. Отрицательный тест проверяет второе ссылочное поле. `check_samples.py`, `hw_read_probe.py`. |
| Q02 | P1 | VERIFIED | Офлайн проверены реальные HTTP envelopes, статусы, details и сценарии NDJSON. Полный live-прогон всех обработчиков требует стенда. `test_http_reply`, `check_samples.py`, `test_ui_camera_stream.mjs`. |
| Q03 | P1 | VERIFIED | Тест транспорта проверяет фрагментированные/составные ответы, переполнение, таймауты и очистку перед следующей транзакцией. `test_device_lock`, `test_http_camera`. |
| Q04 | P1 | FIXED | Исполняемые тесты покрывают барьер STOP, замену сессии, ошибки NVS auth, состояние пресета и NDJSON. Для OTA, сетевой перезагрузки и запуска тест проверяет порядок вызовов по исходнику. Исполнение FreeRTOS, сетевой PUT с ошибками NVS и таймера требуют стенда или интеграционных тестов. |
| Q05 | P2 | VERIFIED | Проверяются регистрация, ветка, метод и обработчик восьми динамических маршрутов. Четыре отрицательных мутации в `check_http_routes.py`. |
| Q06 | P2 | DEFERRED | Добавлены сверки моделей, ND и доступных значений в `test_http_camera` и `test_http_setup`. Полная параметризация драйверов и проверка физической поддержки по каждой модели остаются за пределами выполненного прогона. |
| Q07 | P2 | VERIFIED | Исторический стенд отделён от программной приёмки текущей ветки. SHA стендовой прошивки в источнике отсутствует. |

## Программа аппаратной приёмки

Проводить на согласованном стенде с известной ревизией ESP32, версией целевой прошивки и моделями головы, камеры и оптики. Зафиксировать исходные сетевые настройки и конфигурацию. Обеспечить свободную зону движения, наблюдение за оборудованием и доступный независимый способ остановки. Первые прогоны — на низкой скорости и с записью UART TX/RX, HTTP, reset reason и фактического движения. Успешный TX подтверждает передачу команды, физическую остановку наблюдают отдельно.

| Сценарий | Условия и критерий |
|---|---|
| Старт и аварийный сброс | Провести сначала с отключёнными приводами, затем на согласованном стенде. Проверить кадры STOP по выбранному драйверу до принятия новой скорости, повтор после отказа TX и снятие барьера после успешного STOP всех нужных осей. Отдельно измерить поведение головы между сбросом и первым STOP. |
| OTA | Проверить ожидание, отказ и успешную авторизацию на коротком Lease. При ожидании и отказе STOP по истечении Lease продолжает работать. По истечении времени ожидания авторизации (10 с) контроллер не отправляет отдельный ответ UDP. При успешной авторизации захват шины и успешный STOP предшествуют flash. Воспроизвести на тестовом стенде отказ обязательного STOP и убедиться, что запись не начинается. |
| Сетевой PUT | Проверить на отдельном сегменте при активном Hold. STOP предшествует сохранению и планированию перезапуска, после принятия запроса новая скорость не передаётся до reboot. При отказе STOP перезапуска и изменения конфигурации нет. Отдельно подтвердить отказ NVS и ошибки таймера, затем доступность по новому адресу. |
| Удержание и STOP | Проверить четыре оси из браузера, отпускание, уход фокуса, разрыв Ethernet, ошибки и быстрый повтор. Измерить максимум от истечения Lease и явного STOP до UART и физической остановки, включая задержки при NDJSON, отсутствии камеры, пресетах и записи ириса. |
| Камера и модели | Сверить capability и OSD по каждому реальному драйверу. У PH350 отдельно проверить чтение и запись всех осей оптики, версию, fault, heater и defroster. Проверить отключение/подключение камеры без перезагрузки контроллера. Зафиксировать питание и UART при повторении самопроизвольного выключения. |
| Длительная работа | Записать reset reason, свободный heap, минимальный остаток стека (HWM) задач pt_health и sess_wd через status и задержку STOP под переменной нагрузкой. Сравнить с коротким исходным прогоном и определить длительность приёмки с владельцем стенда. |
| Live HTTP | Перед запуском просмотреть все команды, очистку состояния и восстановление настроек теста. Проверить прежний FAIL с неполным телом запроса, зафиксировать ожидаемый сетевой исход и повторить с точным SHA. |

## Совместимость конфигурации

Новая прошивка читает старые NVS-записи. Новые группы моделей/лимитов и IPv4 сохраняются цельными записями. При откате старая прошивка может прочитать прежние значения из старых ключей. Перед обновлением или откатом на стенде зафиксировать эти значения.

## Исторический стенд 2026-12-03

AW-PH350E + AW-E650E. Запись предыдущего исполнителя, версия загруженной прошивки не зафиксирована.

- Инцидент: live `test_http_api.py` сменил пароль и не вернул — прошивка отдавала `{"applied":true}` вместо `Ack{delivery}` (упущено в C4). Исправлено: ответ `delivery: acknowledged`, возврат пароля в тесте по факту 200/обрыва, CLI `passwd reset` (заводской `admin`). Пароль восстановлен.
- Дефекты прошивки, найденные на железе и исправленные: `GET /api/presets/latest` → 500 (строка маршрута вела в not_ready; `check_http_routes` теперь проверяет обработчик каждой строки); каталог камеры вне схемы (`detail`/`nd`/`metering_area` как `dec_u8`) → `choices` + ключи в OpenAPI, `check_samples.py` валидирует ответы render-функций и live-образцы по схемам; NDJSON values обрывался после `start` — повторная проверка caller читала заголовки, которые esp_http_server стирает после первого чанка → caller фиксируется до потока (`HttpCallerPin`), статический чек `test_http_stream_headers`; переполнение стека `pt_health` (3072 Б; пик ~3150 Б: опрос QID + `bus_trace` 192 Б + snprintf) → перезагрузки раз в ~4 мин → стек 6144 (`include/task_stacks.h`), `sess_wd` 4096, в CLI `status` запас стеков/heap/reset reason; 10 мин нагрузки без сброса, запас pt_health ~2.9 КБ; камера на неподдерживаемые запросы отвечает `ER1:OSD`/`ER1:QSA`, парсер брал хвост за значение (20 пунктов OSD E650, genlock) → 409 `device_rejected` / строка ошибки в потоке; UI: Bearer стирается при logout/экране входа, поля Raw PT/Cam пустые по умолчанию (было `O 1` — команда питания).
- Проверено на железе: live `test_http_api.py` 189 PASS / 1 FAIL (Content-Length без тела → RST, 408 в контракте нет) / 4 SKIP; все GET по схеме; values full 30 значений ~5.3 с; Bearer-поток; питание `POST /api/power` → камера доступна (`#GZ` gz--- → gzC63).
- Движение: lease по шине 800–880 мс от `#P/#T/#Z` до STOP `#x50` (без явного stop); удержание 250 мс — макс. интервал ответов 150–220 мс; pan +20 → физически вправо (инверсия pan в установке, применяется один раз); zoom +30 → tele (позиция C63 → D14); tilt −40 вниз / +40 вверх — подтверждено визуально; focus `#F65` → lease-STOP 900 мс; явный STOP посреди движения — все 4 оси за 30 мс; logout во время движения — STOP сразу после logout (~300 мс от старта, не 800); пресет 50 store (`#M50`) → сдвиг → recall (`#R50`) вернул голову (визуально), latest {50, active}, delete (`#C50`); home → halt + `#R01`, `#S` → s01, голова поехала; запись камеры с чтением и возвратом: bars, detail 0→1→0, red gain 2→10→2. UI в браузере: все панели, вход/выход, values, OSD, STOP, bars — без JS-ошибок.
- Лимиты: `/api/limits/{axis}/toggle` и `PUT` давали 404 (в разбор оси шёл весь хвост `tilt_up/toggle`) → исправлено; toggle `#L1` → `l0`/`l1`, PUT при limit_set=false → 403. Ирис manual: запись `ORS:0`+`ORV:xxx` → 504, т. к. следующий set уходил после ACK, не дождавшись эха камеры → `waitWriteComplete` (ACK + эхо = отправленному, `ER*` → 409, пауза 120 мс через транспорт); manual 20000 → чтение 19987, возврат 57655 → 57591.
- Смена моделей (`PUT /api/bridge/models`): модели переключались, но ответ содержал мусор вместо `head`/`camera` (указатели на строки cJSON после `http_body_free`) → браузер не разбирал JSON → ключи берутся из id модели, тест parse→delete→render. Проверено на железе: he130, ue150, ph360+e600, he870, возврат ph350+e650 — status, caps и каталог камеры следуют выбору; неизвестная модель, нет поля, лишнее поле → 400. Смена модели головы сбрасывает известные лимиты в unknown (так задумано).
- Не проверено на железе: удержание кнопок движения в браузере (логика `hold.js` проверена node-тестом и эквивалентом `hw_step hold`), лимиты/инверсия/сеть/модели/смена пароля из UI, OTA во время движения, многочасовая работа. Камера однажды выключилась сама (между 18:13 и 18:17, команды выключения от моста в записанной части лога нет) — причина не установлена.
- Наблюдения: PH350 не отвечает на `#QSV`, `#RER`, `#HS`, `#DS` (504 честный; caps head_version/heater/defroster=true под вопросом); `#O` = p2 при выключенной камере (залипание, известно ccam); esp_http_server однопоточный — пока идёт поток values (~5 с), остальные запросы, включая STOP, ждут (движение всё равно снимает lease-watchdog).

## Изменённые файлы

<details>
<summary>Перечень файлов ветки</summary>

```text
M	ESP_CAM/PLAN.md
M	ESP_CAM/api/openapi.yaml
M	ESP_CAM/include/eth_lan8720.h
M	ESP_CAM/include/http_auth.h
M	ESP_CAM/include/http_device.h
M	ESP_CAM/include/http_diag_core.hpp
M	ESP_CAM/include/http_gate.h
M	ESP_CAM/include/http_head_core.hpp
M	ESP_CAM/include/http_json.h
M	ESP_CAM/include/http_motion_core.hpp
M	ESP_CAM/include/http_setup_core.hpp
M	ESP_CAM/include/ota_busy.h
M	ESP_CAM/include/ph350_ctrl.h
M	ESP_CAM/src/cli_eth01.cpp
M	ESP_CAM/src/eth_lan8720.cpp
M	ESP_CAM/src/http_auth.cpp
M	ESP_CAM/src/http_camera.cpp
M	ESP_CAM/src/http_camera_core.cpp
M	ESP_CAM/src/http_device.cpp
M	ESP_CAM/src/http_diag.cpp
M	ESP_CAM/src/http_diag_core.cpp
M	ESP_CAM/src/http_gate.cpp
M	ESP_CAM/src/http_head.cpp
M	ESP_CAM/src/http_head_core.cpp
M	ESP_CAM/src/http_json.cpp
M	ESP_CAM/src/http_motion.cpp
M	ESP_CAM/src/http_observe.cpp
M	ESP_CAM/src/http_reply.cpp
M	ESP_CAM/src/http_session.cpp
M	ESP_CAM/src/http_setup.cpp
M	ESP_CAM/src/http_setup_core.cpp
M	ESP_CAM/src/http_status.cpp
M	ESP_CAM/src/main_eth01.cpp
M	ESP_CAM/src/ota_espota.cpp
M	ESP_CAM/src/ph350_ctrl.cpp
M	ESP_CAM/src/rs422_uart.cpp
M	ESP_CAM/src/www/js/app.js
M	ESP_CAM/src/www/js/hold.js
A	ESP_CAM/tools/auth_host/auth_host.hpp
A	ESP_CAM/tools/auth_host/esp_http_server.h
A	ESP_CAM/tools/auth_host/esp_log.h
A	ESP_CAM/tools/auth_host/esp_random.h
A	ESP_CAM/tools/auth_host/esp_timer.h
A	ESP_CAM/tools/auth_host/freertos/FreeRTOS.h
A	ESP_CAM/tools/auth_host/freertos/semphr.h
A	ESP_CAM/tools/auth_host/mbedtls/sha256.h
A	ESP_CAM/tools/auth_host/nvs.h
M	ESP_CAM/tools/check_http_routes.py
M	ESP_CAM/tools/check_samples.py
M	ESP_CAM/tools/check_ui.py
M	ESP_CAM/tools/host_tests.ps1
M	ESP_CAM/tools/hw_read_probe.py
A	ESP_CAM/tools/mocks/http_reply/esp_err.h
A	ESP_CAM/tools/mocks/http_reply/esp_http_server.h
M	ESP_CAM/tools/test_device_lock.cpp
M	ESP_CAM/tools/test_http_api.py
A	ESP_CAM/tools/test_http_auth.cpp
A	ESP_CAM/tools/test_http_auth.py
M	ESP_CAM/tools/test_http_camera.cpp
M	ESP_CAM/tools/test_http_diag.cpp
M	ESP_CAM/tools/test_http_head.cpp
M	ESP_CAM/tools/test_http_motion.cpp
A	ESP_CAM/tools/test_http_reply.cpp
M	ESP_CAM/tools/test_http_setup.cpp
M	ESP_CAM/tools/test_motion.cpp
A	ESP_CAM/tools/test_ui_camera_stream.mjs
M	ESP_CAM/tools/test_ui_hold.mjs
M	libs/ccam/README.md
M	libs/ccam/include/devices/camera_device.hpp
M	libs/ccam/include/transport/transport.hpp
M	libs/ccam/src/camera_device.cpp
M	libs/ccam/src/pt_device.cpp
M	libs/ccam/src/transport.cpp
```

</details>
