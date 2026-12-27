# SlidingLog для SlidingText

Скопируйте sliding_log.hpp в приложение. Свяжите цель с `Nextion::Nextion`.
В Editor создайте SlidingText с именем sl0 на странице 4, ID 2. Включите
Send Component ID для нажатия и отпускания. Для настроек по умолчанию
выделите минимум 64 байта текста на панели и задайте высоту меньше трёх строк,
чтобы проверить прокрутку.

```cpp
#include "sliding_log.hpp"

struct LogUi : nex::Ui {
  example::SlidingLog<>* log = nullptr;
  void onEvent(const nex::Event& e) override {
    if (log) log->touch(e, nex::os::now());
  }
  void onEnter(uint8_t page) override {
    if (log && page == 4) log->resume();
  }
};

// uart открыт. Создайте эти объекты до запуска задач.
LogUi ui;
nex::Application<> app(uart, ui);
example::SlidingLog<> journal(app, "sl0", 4, 2);

bool startDisplay() {
  ui.log = &journal;
  journal.push("Boot");
  return app.start();
}

// Планируйте вызов через app.postForPage(4, refreshLog).
void refreshLog(void*) {
  auto result = journal.tick(app, nex::os::now());
  if (result != nex::Error::Ok) {
    // Запишите ошибку и повторите на следующем такте.
  }
}
```

Вызывайте push, touch и tick в одной задаче UI. Из других задач передавайте
события через postForPage, проверяя результат постановки. Для обновления
достаточно планировать refreshLog каждые 50 мс, пока страница активна.
Не вызывайте tick из IRQ или протокольной задачи. Два чтения при отпускании
могут блокировать UI до ответа панели.

* Кольцо из mem::makeArray хранит три строки по 20 байт. При заполнении оно
  заменяет старейшую строку. overwritten() считает замены.
* push принимает одну строку без управляющих символов и 0xFF. Слишком длинная
  строка возвращает Overflow без изменения журнала. Кавычки и обратный слеш
  экранируются. В буфер копируются байты, не указатели.
* Нажатие останавливает вывод. Записи продолжают поступать в кольцо. Через
  120 мс после отпускания tick читает offset и maximum. В пределах 48 пикселей
  от конца вывод возобновляется. Для принудительного возврата вызовите resume().
* Размеры Rows и Width задаются параметрами шаблона. Весь снимок с именем,
  разделителями и экранированием должен поместиться в один кадр Nextion.
  При переполнении уменьшите окно. Ошибки очереди можно повторить. Если текст
  уже принят, повторяется только команда прокрутки.

## Проверка

```sh
cmake -S Nextion -B build/nextion
cmake --build build/nextion --target nextion_sliding_log
ctest --test-dir build/nextion -R sliding_log --output-on-failure
```

check.hpp подменяет порт и проверяет команды. Этот же сценарий выполняется
в QEMU под FreeRTOS из Embedded-Archive/labs/Nextion. Реальную отрисовку и
касания проверяют отдельно на панели.
