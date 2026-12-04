#pragma once
#include <cstdint>
#include "mem/obj_registry.hpp"
#include "../core/nexMessages.hpp"
#include "../core/nexTypes.hpp"

/** Объектная модель UI: `IPage`, `Page<>`, `Component` и регистрация в `IAppUI`. */

namespace nex {

    class Application;
    class IAppUI;
    class IPage;
    class Component;

    /** Реестр страниц: id = `IPage::ID`, плотно с 0. */
    using PageRegMode = mem::WithIds<uint8_t>;
    using PageReg = mem::ObjRegistry<IPage, PageRegMode>;
    /** Реестр виджетов страницы: panel id с `kFirstCompId`. */
    using CompRegMode = mem::WithIds<uint8_t, kFirstCompId>;
    using CompReg = mem::ObjRegistry<Component, CompRegMode>;

    namespace detail {
        void registerPage(IAppUI& app, IPage& page) noexcept;
        void registerComponent(IPage& page, Component& c) noexcept;
    } // namespace detail
    inline constexpr Literal kUnnamedPageLexeme{""};

    /**
     * Базовая страница без шаблона: `Application` хранит `IPage*`.
     * Касание: `route.comp == kPageCompId` — `onTouchPage`; иначе `getComponent` → `Component::onTouch`.
     * Конкретная страница с таблицей виджетов — `Page<MaxWidgets>` (число виджетов, panel id 1…N).
     */
    class IPage {
    public:
        const Literal name;
        const uint8_t ID;
        /** Родительское приложение (регистрация, маршрутизация, команды). */
        Application& app;

        /** Регистрирует страницу в `application` по полю `ID`. */
        IPage(IAppUI& application, const Literal& pageObjName, uint8_t id) noexcept;
        virtual ~IPage() = default;

        /** `true`, если панель сейчас на этой странице (`app.currentPage() == ID`). */
        [[nodiscard]] bool isCurrent() const noexcept;

        /** Касание по этой странице: фильтр `route.page`, затем `onTouchPage` при `route.comp == 0`, иначе виджет. */
        virtual void onTouch(const msg::evTouch& e);

        [[nodiscard]] bool dispatchUserEvent(const msg::evUserComp& e) noexcept;
        virtual void onUserEvent(const msg::evUserComp&) noexcept {}

        /** Touch с `route.comp == kPageCompId` — касание по странице (NIS). */
        virtual void onTouchPage(const msg::evTouch& e) { (void)e; }

        /** Панель перешла на эту страницу: `msg::evPage`, новый `page` отличается от предыдущего в `Application`. */
        virtual void onLoad() {}
        /** Панель уходит с этой страницы на другую (`page` меняется); до обновления `Application::currentPage()`. */
        virtual void onExit() {}
        /** `status == Code::AppError`; далее — `Component::onStatus` по `comp`. */
        virtual void onStatus(const msg::Status& status, Route route);

        /** Ответ MCU `MsgBox`, маршрутизированный на эту страницу (`comp == 0`). */
        virtual void onMsgBox(const msg::evMsgBox& e) { (void)e; }

        /**
         * Modal MsgBox закрыт, новый не открыт, `refreshPage` уже в очереди.
         * Перерисовка HMI (setState / тексты) после ref.
         */
        virtual void onAfterMsgBox(const msg::evMsgBox& e) { (void)e; }

        /** Ответ `get` по `route` на этой странице: `Component::onResponse`, затем хук страницы в override. */
        virtual void onResponse(const msg::getNumeric& response, Route route, uint8_t tag);
        virtual void onResponse(const msg::getString& response, Route route, uint8_t tag);

        /** Виджет из `storage()` по panel `comp`; `nullptr` для `kPageCompId` и неизвестного id. */
        Component* getComponent(uint8_t comp) noexcept;
        /** Зарегистрированных виджетов на странице (без `kPageCompId`). */
        uint8_t compCount() const noexcept;

    private:
        MEM_OBJ_REGISTRY_FRIEND;
        friend void detail::registerComponent(IPage& page, Component& c) noexcept;

        /** `ID` фиксирован при создании; реестр страниц его не меняет. */
        void set_id(uint8_t) noexcept {}

    protected:
        virtual CompReg& storage() noexcept = 0;
    };

    /**
     * Объект компонента на странице Nextion (MCU: `name` ↔ objname, `type` ↔ атрибут type, `id()` ↔ id).
     * Внутри хранится копия-представление `nex::Literal` (указатель на литерал + длина); буфер символов — как у исходного литерала.
     *
     * Привязка к `IPage`: компонент регистрируется на странице (`page.ID`, `id()`).
     *
     * В `nexWidgets.hpp` у наследников перечислены только атрибуты, характерные для данного типа виджета.
     */
    class Component {
    public:
        /** Виды компонентов; числовые коды — как у одноимённого атрибута в NIS. */
        enum class Type : uint8_t {
            Waveform        = 0, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), ch, bco(pic, picc), gdc, gdw, gdh, pco0, pco1, pco2, pco3, dis, x, y, w, h
            Slider          = 1, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image), wid, hig, bco(pic, picc), bco1(pic1, picc1), pco, val, maxval, minval, ch, x, y, w, h
            Gmov            = 2, //type, id, objname, vscope, drag, aph, effect, vid, en, loop, dis, tim, stim(RO), qty(RO), x, y, w, h
            Video           = 3, //type, id, objname, vscope, drag, aph, effect, from(RO: internal, external), vid(path, when from=external), en, loop, dis, tim, stim(RO), qty(RO), x, y, w, h
            Audio           = 4, //type, id, objname, vscope, from(RO: internal, external), vid(path, when from=external), en, loop, tim, stim(RO)
            TouchCap        = 5, //type, id, objname, vscope, val(RO)
            Timer           = 51, //type, id, objname, vscope, tim, en
            Variable        = 52, // NIS `va`; sta=Number → NumericVariable (val); sta=String → StringVariable (txt, txt_maxl); один code type в панели, два класса в nexWidgets.hpp
            DualStateButton = 53, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), font, bco (pic, picc), bco2(pic2, picc2), pco, pco2, xcen, ycen, val, txt, txt_maxl, isbr, spax, spay, x, y, w, h
            Number          = 54, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), key, font, bco (pic, picc), pco, xcen, ycen, val, length, format, isbr, spax, spay, x, y, w, h
            ScrollText      = 55, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), key, font, bco (pic, picc), pco, xcen, ycen, dir, dis, tim, en, txt, txt_maxl, isbr, spax, spay, x, y, w, h
            Checkbox        = 56, //type, id, objname, vscope, drag, aph, effect, bco, pco, val, x, y, w, h
            Radio           = 57, //type, id, objname, vscope, drag, aph, effect, bco, pco, val, x, y, w, h
            QRCode          = 58, //type, id, objname, vscope, drag, aph, effect, dis, bco, pco, txt, txt_maxl, x, y, w, h
            XFloat          = 59, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), key, font, bco (pic, picc), pco, xcen, ycen, val, vvs0, vvs1, isbr, spax, spay, x, y, w, h
            ExternalPicture = 60, //type, id, objname, vscope, drag, aph, effect, path, x, y, w, h
            ComboBox        = 61, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), font, bco, pco, xcen, ycen, spax, dis, txt, txt_maxl, up, pco3(color of arrow), bco1(cell bg color), pco1(font color), path, path_m(RO), dir, qty, vvs0, val, bco2(select bg color), pco2(select font color), hig, down, mode, wid, vvs1, ch, x, y, w, h
            SlidingText     = 62, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), font, bco, pco, xcen, left, ch, txt, txt_maxl, isbr, spax, spay, maxval_y, val_y, x, y, w, h
            FileStream      = 63, //type, id, objname, vscope, val, qty(RO), en(RO), method: open, read, write, close, find
            FileBrowser     = 65, //type, id, objname, vscope, drag, aph, effect, sta(cropimage, color, image, transparent), font, bco, pco, pco2, bco2, left, ch, dir, filter, val, txt(RO), qty(RO), dis, spax, spay, maxval_y, maxval_x, val_x, val_y, psta(RO), pic1, pic2, vvs2, buffsize(RO), fwarning(RO), x, y, w, h
            DataRecord      = 66, //type, id, objname, vscope, drag, aph, effect, sta(cropimage, color, image, transparent), font, bco (pic, picc), pco, xcen, path, lenth(RO), maxval(RO), val(RO), length, format, dir, mode, dis, order, qty(RO), spax, hig, left, gdc, gdw, gdh, bco1, pco1, bco2, pco2, val, txt(RO), ch, maxval_y, val_y, maxval_x, val_x,  y, w, h 
            ToggleSwitch    = 67, //type, id, objname, vscope, drag, aph, effect, val, bco, pco, bco2, pco2, pco1(font color), font, dis, txt (txt_maxl = 24), x, y, w, h  
            TextSelect      = 68, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), font, bco (pic, picc), pco(font color), pco2(selected font color), spax, hig, dis, pco1(line color), txt(RO), val, ch, path, path_m(RO), x, y, w, h
            Button          = 98, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), font, bco (pic, picc), bco2(pic2, picc2), pco(font color), pco2(pressed font color), xcen, ycen, txt, txt_maxl, isbr, spax, spay, x, y, w, h
            ProgressBar     = 106, //type, id, objname, vscope, drag, aph, effect, sta (color, image), val, dis (only when sta=color), bco (bpic), pco (ppic), x, y, w, h
            Hotspot         = 109, //type, id, objname, vscope, pos(x,y), w, h
            Picture         = 112, //type, id, objname, vscope, drag, aph, effect, pic, x, y, w, h
            CropPicture     = 113, //type, id, objname, vscope, drag, aph, effect, picc, x, y, w, h
            Text            = 116, //type, id, objname, vscope, drag, aph, effect, sta (cropimage, color, image, transparent), key, font, bco (pic, picc), pco, xcen, ycen, pw, txt, txt_maxl, isbr,spax, spay, x, y, w, h
            PageComponent   = 121, //type, id, vscope, effect, up, down, left, right, sta(no background, color, image), bco(pic) - when sta != no background, x, y, w, h
            Gauge           = 122, //type, id, objname, vscope, drag, aph, effect, sta(cropimage, color, image, transparent), bco(picc, pic) - when sta != transparent, val, format, up, down, left, pco, pco2, hig, vvs0, vvs1, vvs2, x, y, w, h
        };

        IPage& page;
        const Literal name;
        /** Вид этого экземпляра (тот же код, что атрибут `type` объекта на панели). */
        const Type type;
        /** NIS `vscope=global`: с чужой страницы кадр `page.name` / `page.name.attr`. */
        const bool global;
        uint8_t id() const noexcept { return id_; }

        /**
         * `true`, если кадр на этот объект можно слать: global или страница текущая.
         * Иначе `onStatus(ComponentStatus::LocalOffPage)` и `false`.
         */
        [[nodiscard]] bool canAccess() const noexcept;

        /**
         * `@p id` — panel id (`≥ kFirstCompId`) или `0` = автослот при регистрации
         * (не panel id; на панели у виджетов id начинается с 1).
         * `@p global` — vscope; по умолчанию local.
         */
        Component(IPage& owner, const Literal& compName, Type compType, uint8_t id = 0,
                  bool global = false) noexcept;

        virtual void onTouch(const msg::evTouch& e);
        
        /** Ответ `get` (0x71 / 0x70); `tag` — атрибут, заданный при запросе. */
        virtual void onResponse(const msg::getNumeric& response, uint8_t tag);
        virtual void onResponse(const msg::getString& response, uint8_t tag);

        /** `status != Success` с маршрутом на этот компонент. */
        virtual void onStatus(const msg::Status& response);

        // Локальный прикладной сигнал. Пользовательские UART-кадры используют onUserEvent().
        virtual void onUser(uint8_t, uint8_t) {}
        virtual void onUserEvent(const msg::evUserComp&) noexcept {}

        /** Ответ MCU `MsgBox`, маршрутизированный на этот компонент. */
        virtual void onMsgBox(const msg::evMsgBox& e) { (void)e; }

    private:
        MEM_OBJ_REGISTRY_FRIEND;

        void set_id(uint8_t id) noexcept { id_ = id; }
        uint8_t id_;
    };

    /**
     * Страница с `ObjRegStore<Component, MaxWidgets, CompRegMode>` — только виджеты (panel id 1…N).
     * `kPageCompId` в реестре не хранится; `getComponent(0)` всегда `nullptr`.
     */
    template <uint8_t MaxWidgets>
    class Page : public IPage {
        static_assert(MaxWidgets < 255u, "Page: MaxWidgets must be < 255");
        static constexpr size_t kRegistryCapacity = (MaxWidgets > 0u) ? static_cast<size_t>(MaxWidgets) : 1u;

    public:
        using IPage::IPage;

    protected:
        CompReg& storage() noexcept override { return _components; }

    private:
        mem::ObjRegStore<Component, kRegistryCapacity, CompRegMode> _components;
    };

    /*
     * ---------------------------------------------------------------------------
     * Дерево наследования C++ (соответствует `nexCompImpl.hpp` + листья в `nexComponents.hpp` / `nexExComponents.hpp`).
     * `IPage`, `Page<>`, `Component` — `namespace nex`; базы и листья виджетов — `namespace nex::comp`.
     * У узла — только дельта к родителю. Комментарии у `enum Type` выше — эталон атрибутов NIS.
     *
     *   PageComponent (121)                    // нет C++-листа
     *   Component                              // type(RO), id(RO), vscope(RO); objname(RO) где есть
     *   │
     *   ├── Timer                              // setPeriod; enable/disable
     *   ├── NumericVar                         // val (`type`=52, sta=Number)
     *   ├── StringVar<TxtMaxL>                 // txt (`type`=52, sta=String)
     *   ├── Audio                              // nexExComponents: from(RO); vid; en; loop; tim; stim(RO)
     *   ├── TouchCap (5)                       // нет C++-листа
     *   ├── FileStream                         // nexExComponents: val; qty(RO); en(RO); open/read/write/close/find
     *   │
     *   └── TouchArea                          // x, y, w, h; setTouchable; click
     *       ├── Hotspot
     *       │
     *       └── Drawable                         // drag, aph, effect; refresh; show/hide; placeAbove; move
     *           ├── ExternalPicture            // nexExComponents: path
     *           ├── MediaComponent             // nexExComponents: setVideoId; en; loop; dis; tim; stim(RO); qty(RO)
     *           │   ├── Gmov
     *           │   └── Video                  // from(RO); vid
     *           │
     *           ├── Waveform<S, ChN>           // bg (WfBackground); ch[].setColor/add/addt; setDataScale
     *           ├── ProgressBar<S>             // value; bg (PbBackground); bar (PbBar)  [S = Color | Image]
     *           ├── Picture                    // pic (Drawable, не Styled)
     *           ├── CropPicture                // picc (Drawable, не Styled)
     *           │
     *           └── Styled<S>                  // bg (Background<S>) — compile-time sta
     *               ├── QRCode                 // setPenColor; setDataSpacing; setText
     *               ├── Gauge                  // setAngle; center; pointer
     *               ├── Slider<S>              // value; cursor; bg; bg2
     *               │
     *               ├── Printable<S>           // font (FontColor → FontId → Font)
     *               │   ├── DataFile           // nexExComponents: txt; left; ch; qty(RO); spax; val_x/val_y
     *               │   │   ├── DataRecord     // path; format; dir (заголовки); setFieldCount; setColumnSpacing(dis); …
     *               │   │   └── FileBrowser    // dir (папка); filter; setScrollStep(dis); setSelBgColor/Color; …
     *               │   ├── ListSelect         // path; val; setCellSize
     *               │   │   ├── ComboBox       // border; arrow; cells; isOpened; setVAlign; setHAlign
     *               │   │   └── TextSelect     // setSelColor; setLineColor; setSelectionLine; path/val (без txt mirror)
     *               │   │
     *               │   └── Multiline          // setLineSpacing; setWordWrap; setHAlign
     *               │       ├── Textual        // setText
     *               │       │   ├── SlidingText // txt; setShowProgressBar; val_y; maxval_y (RO); setVAlign=delete; (ch — не в API)
     *               │       │   │   └── SlidingLog // follow-tail лог; HMI: Press+Release 0x65
     *               │       │   ├── Text       // setVAlign; txt; enablePassword/disablePassword
     *               │       │   ├── ScrollText // setVAlign; txt; setScrollDirection; setScrollStep; setPeriod; enable/disable
     *               │       │   └── ButtonBase  // setVAlign; pressed (Pressed<S>)
     *               │       │       ├── Button
     *               │       │       └── DualStateButton  // val
     *               │       └── Numeric        // setVAlign; val
     *               │           ├── Number     // setDigitCount; setFormat
     *               │           └── XFloat     // setFormat(before, after)
     *               │
     *               └── Selection              // setMarkerColor; val; bg
     *                   ├── Checkbox
     *                   ├── Radio
     *                   └── ToggleSwitch       // pressed (PressedMarker); font (FontId<1>); setLabelGap; txt
     *
     * Пояснения:
     *
     * - Без геометрии (прямые потомки Component): Timer, NumericVar, StringVar, Audio, FileStream.
     * - Waveform и ProgressBar — Drawable, не Styled: фон через `resources::WfBackground` / `PbBackground`, не `Background<S>`.
     * - Шрифт: `Printable::font` — `resources::Font`; у ToggleSwitch подпись — `FontId<1>` (pco1); нажатое — `Pressed` / `PressedMarker`.
     * - `pco` / `pco1` / `pco2` в NIS — разные роли; не смешивать с `pco0…3` каналов Waveform.
     * - ComboBox vs TextSelect: общая база ListSelect (path, val, hig); дельта — раскрывающийся список vs подсветка строки.
     * - Листья без C++: TouchCap (5), PageComponent (121). Остальное — `nexComponents.hpp` + `nexExComponents.hpp`.
     *
     * resources (поля внутри виджетов, не узлы наследования):
     *   Background<S,i>  Pressed<S>  PressedMarker  FontColor/FontId/Font
     *   ComboBorder/Arrow/Cells  PbBackground/PbBar  WfBackground/WaveformChannels
     *   GaugeCenter/Pointer  Cursor
     */

} // namespace nex
