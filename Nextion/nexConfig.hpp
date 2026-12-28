#pragma once

/** Размер очереди `Session` (`NEX_SESSION_QUEUE_CAPACITY`); переопределить в `build_flags` проекта. */
#ifndef NEX_SESSION_QUEUE_CAPACITY
#define NEX_SESSION_QUEUE_CAPACITY 64u
#endif

/** Байты после заголовка, включая поле LEN, без терминатора. */
#ifndef NEX_RX_MAX_PAYLOAD
#define NEX_RX_MAX_PAYLOAD 64u
#endif

/** Максимум байтов RX за один вызов Application::update(). */
#ifndef NEX_RX_BYTE_BUDGET
#define NEX_RX_BYTE_BUDGET 256u
#endif

#ifndef NEX_TX_MAX_PAYLOAD
#define NEX_TX_MAX_PAYLOAD 160u
#endif
