/**
 * @file comm/comm.hpp
 * @brief Общий вход стека comm: задачи, кадр, протокол и транспорт.
 *
 * Отдельные заголовки подключаются и сами по себе.
 */
#pragma once

#include "comm/job.hpp"
#include "comm/timed_job.hpp"
#include "comm/job_net.hpp"

#include "comm/frame.hpp"
#include "comm/protocol.hpp"
#include "comm/iservice.hpp"

#include "comm/flag_guard.hpp"
#include "comm/tx_job.hpp"
#include "comm/tx_slot.hpp"
#include "comm/transport.hpp"
