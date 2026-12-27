# Nextion 1.0.0-rc5

Кандидат проверен программно. Аппаратные результаты RC4 относятся только к RC4.
[Руководство](GUIDE.ru.md) · [Компоненты](COMPONENTS.ru.md) · [Примеры](../examples/quickstart/)

## Переход с RC4

1. Обновите Embedded и проект Suite43 согласованной парой. Создайте новый каталог сборки.
2. Замените цели Event, Full и Service одной целью `Nextion::Nextion`.
   Уберите NEXTION_BUILD_FULL и NEXTION_BUILD_SERVICE. Опциональная цель
   `Nextion::Generated` по-прежнему даёт доступ к сгенерированному файлу.
3. Подключите `<nex.hpp>`. Вместо `nex::v1::Application` используйте `nex::Application`.
   Узкие заголовки лежат в `nex/`. Приложению на STM32 нужны FreeRTOS и NEX_FREERTOS.
4. Повторно сгенерируйте привязки HMI. Формат v1 теперь выбран по умолчанию
   в CLI, CMake и PlatformIO при генерации компонентов. Его имя осталось в маркерах файлов.
   `--profile legacy` предназначен для старых таблиц ID. Версия языка остаётся C++20.
5. Перепроверьте чтения. `get(field)` и `get(descriptor)` возвращают `Result<T>`.
   Задача ждёт ответ. Вызов из протокольной задачи возвращает `Error::Unsafe`.
   `readAll` делает несколько последовательных чтений. Они не являются одним снимком панели.
   При переносе старого callback-кода вынесите чтение в рабочую задачу.
6. Замените `service(..., true)` вызовом `serviceOnPage(transfer, request, quietPage)`.
   Укажите известную тихую страницу. `Global` отклоняется. Не передавайте произвольную
   текущую страницу без проверки её назначения.

## Границы API

| Назначение | Поддерживаемый путь |
| --- | --- |
| Жизненный цикл | Application, Config, Ui, start, stop, ready |
| Навигация | navigate, currentPage, pagePrepared, Dialog |
| События | Event, EventMap, Route, post, postForPage |
| Атрибуты | write, snapshot, accept, status, get, readAll |
| Система | методы SystemApi, sleep, wake, sleeping |
| Диагностика | statistics, protocolSnapshot, resetStatistics, protocolSpare, uiSpare |
| Передачи | ServiceConfig, Transfer, Files, TftUpload, ReaderSource, cancelTransfer |
| Низкий уровень | command только для доверенных команд, panelResetConfirmed после физического сброса |

`submit` и `reject` скрыты у Application. Определения протокола остаются видны
шаблонам в заголовках. Они не входят в контракт пользовательского API.
Старые AppUI, RequestApp, FullUI, ServiceApp и overlay оставлены в tests/rc4
для регрессий. Они не собираются в производственную библиотеку.

## Компоненты

Типизированные компоненты RC4 сохранены, включая разные Checkbox, Radio и
ToggleSwitch. Тест tests/api.cpp проверяет совместимость каждого листового типа
с дескрипторами Editor. Text, Button, DualStateButton, списки, элементы выбора,
графики, картинки, мультимедиа и файловые компоненты см. в [справочнике](COMPONENTS.ru.md).
Старый comp::Number соответствует виджету Numeric. Новый Number<T> задаёт
числовое поле. Старые базовые классы страниц заменяются Ui и обработчиками.
Вместо старого comp::SlidingLog используйте
[прикладной пример SlidingLog](../examples/sliding_log/) поверх SlidingText и mem20.
Он хранит ограниченное окно строк и приостанавливает вывод при прокрутке.
Это пример для адаптации в проекте, исходная совместимость со старым классом отсутствует.

## Память Suite43

STM32F407VGT6, GNU Arm GCC 14.3.1, C++20, -Os, без LTO, сборка с удалением
неиспользуемых секций. RAM равна сумме .data и .bss, Flash равна сумме .text,
.rodata и .data. Статическая RAM включает статические стеки. Это не оценка
свободного места на стеке. CMake использовал те же HAL, FreeRTOS, CMSIS и
скрипт линковки, что и соответствующая сборка PlatformIO.

| Сборка | RAM RC4 | RAM RC5 | Flash RC4 | Flash RC5 |
| --- | ---: | ---: | ---: | ---: |
| PlatformIO suite43_hmi | 30240 | 29168 | 79280 | 73888 |
| CMake suite43_hmi | 30244 | 29172 | 79256 | 73864 |
| PlatformIO suite43_qemu | 30240 | 29168 | 79272 | 73880 |
| PlatformIO suite43_nav | 30240 | 29168 | 48352 | 42936 |

Transfer хранит единственную транзакцию, её команду, Gateway и ServiceSession.
Размер файла firmware.bin для suite43_hmi уменьшился с 79704 до 74312 байт.
Размер объекта Transfer уменьшился с 1616 до 536 байт. Размер Application<ServiceConfig>
с настройками по умолчанию остался 13364 байта. На одну одновременную операцию
нужен один Transfer. Уберите ServiceConfig и Transfer, если передачи не нужны.

## Время

По три серии из 50 успешных чтений dp на ПК после пяти прогревочных запросов
в каждой серии. Медиана RC4 и RC5 составила 46,407 и 46,417 мс. На 95-м
процентиле получено 63,020 и 62,561 мс. Время включает работу планировщика ОС.
Один прогон QEMU от запуска до завершения 1000 циклов Controls → Numbers →
Controls занял 96,31 и 89,91 с соответственно. Нагрузка ПК менялась. Эти
данные не доказывают ускорения на STM32.

## Проверка

Запустите CTest, tests/negative.py и tests/protocol_literals.py. В лаборатории
используйте check_hmi.py и verify.py с --faults. До стабильного релиза нужны
проверка на реальной панели, включая прерывание передачи и восстановление
соединения, проверка запаса стеков и длительный прогон.
