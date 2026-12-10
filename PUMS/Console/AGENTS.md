# PUMS Console — контекст для агентов

Источник субагентов и шаблон оркестратора: [gleykinmyu/tools](https://github.com/gleykinmyu/tools) (`cursor/`). В этом репозитории — **проектная копия** в `.cursor/agents/` и `.cursor/rules/orchestrator.mdc` (правило `@orchestrator`).

## Стек

- Прошивка: STM32F407, PlatformIO (`platformio.ini`), C++17 (`-std=gnu++17`).
- Host-проверки протокола SMCP: `host/` (`clang++`, C++17), библиотеки в `../../libs` (монорепо Embedded).
- Новый стек SMCP: `src/smcp/new_smcp/` (см. `src/smcp/new_smcp/README.md`).

## Ограничения кода

- Следуй стилю соседних файлов: embedded, без исключений и динамической памяти, если их нет в окружающем коде.
- Сериализация кадров: `bitsery::custom`, MSB-first.

## Команды проверки (типовые)

Сборка host-тестов (из корня Console):

```bash
make -C host              # bus, node, smcp_check, segment_check
```

Таргеты по протоколам (после правок в `new_smcp` или `host/*_check.cpp`):

```bash
make -C host proto-check
make -C host arp-check
make -C host hb-check
make -C host base-check
make -C host frame-check
make -C host segment-check
```

Прошивка (нужен PlatformIO и тулчейн ARM):

```bash
pio run -e console
pio run -e test
```

## Где что искать

| Область | Путь |
|---------|------|
| ARP / HB / base протоколы | `src/smcp/new_smcp/proto/` |
| Host-тесты | `host/*_check.cpp`, `host/Makefile` |
| Старый SMCP / интеграция | `src/smcp/`, `libs/smcp` |
| clangd / compile_commands | `tools/`, `README.md`, `extra_scripts` в `platformio.ini` |

## Handoff

По завершении крупного этапа оркестратор может писать сжатый статус в `.cursor/state/HANDOFF.md` (цель, сделано, файлы, проверки, следующий шаг).