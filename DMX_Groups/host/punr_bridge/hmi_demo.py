"""Host-side demo HMI payloads (§13) — applied on TCP connect, not in panel ``*.nx``."""
from __future__ import annotations

from .demo_catalogs import DEMO_CATALOG_FILENAMES
from .hmi_commands import set_text
from .matrix_sync import PIC_IND_MIXED, PIC_IND_ON
from .punr_app import (
    CHANNELS_TOTAL,
    GROUPS_TOTAL,
    ChannelMode,
    MatrixKind,
    PunrApplication,
)

DEMO_CATALOG_TITLE = "Каталог demo"
DEMO_GROUPS_CTX_ON = "ON: 12"
DEMO_GROUPS_CTX_MIX = "MIX: 3"
DEMO_GROUPS_CTX_SEL = "SEL: 0"
DEMO_CH_GROUP_TITLE = "Группа demo"
DEMO_CH_ALL_TITLE = "Все каналы"
DEMO_CH_EDIT_NAMES_TITLE = "Имена каналов"
DEMO_CH_EDIT_MEMBERS_TITLE = "Состав группы"
DEMO_CH_CTX_COUNT = "rng 0 m0"

DEMO_SETTINGS_LINES: tuple[str, ...] = (
    "Язык: Русский",
    "Подсветка группы: вкл",
    "Автосохранение: 5 мин",
    "Звук клавиш: выкл",
    "Тема: тёмная",
    "IP: 192.168.1.10",
    "Маска: 255.255.255.0",
    "Шлюз: 192.168.1.1",
    "DMX universe: 1",
    "Скорость UART: 115200",
    "Версия ПО: 1.0.0-demo",
    "Сборка: 2025-12-05",
    "Сброс настроек: н/д",
    "Калибровка дисплея: н/д",
    "Журнал: 128 записей",
)


def populate_demo_model(app: PunrApplication) -> None:
    """MCU model state matching former on-panel demo visuals."""
    app.catalog_name = DEMO_CATALOG_TITLE
    for g in app.groups:
        g.highlighted = False
    base = app.pagination.page_base_object_index()
    for j in range(28):
        if j % 5 != 2:
            continue
        abs_i = base + j
        if 0 <= abs_i < GROUPS_TOTAL:
            app.groups[abs_i].highlighted = True
    if app.matrix_kind == MatrixKind.CHANNELS:
        for j in range(CHANNELS_TOTAL):
            app.channels[j].on = True
            app.channels[j].in_group_mask = j % 4 != 1


def demo_catalog_commands() -> list[str]:
    return [
        set_text(f"catalogs.bRow{i}", name)
        for i, name in enumerate(DEMO_CATALOG_FILENAMES)
    ]


def demo_settings_commands() -> list[str]:
    return [
        set_text(f"settings.tSet{i:02d}", line)
        for i, line in enumerate(DEMO_SETTINGS_LINES)
    ]


def demo_channels_ctx_commands(app: PunrApplication) -> list[str]:
    if app.channel_mode == ChannelMode.GROUP:
        title = DEMO_CH_GROUP_TITLE
    elif app.channel_mode == ChannelMode.EDIT_NAMES:
        title = DEMO_CH_EDIT_NAMES_TITLE
    elif app.channel_mode == ChannelMode.EDIT_MEMBERS:
        title = DEMO_CH_EDIT_MEMBERS_TITLE
    else:
        title = DEMO_CH_ALL_TITLE
    return [
        set_text("channels.tCtxTitle", title),
        set_text("channels.tCtxCount", DEMO_CH_CTX_COUNT),
    ]


def demo_groups_shell_commands(app: PunrApplication) -> list[str]:
    cmds = [
        set_text("groups.tCatalog", app.catalog_name),
        set_text("channels.tCatalog", app.catalog_name),
        set_text("groups.tCountOn", DEMO_GROUPS_CTX_ON),
        set_text("groups.tCountMixed", DEMO_GROUPS_CTX_MIX),
        set_text("groups.tCountSel", DEMO_GROUPS_CTX_SEL),
    ]
    cmds.extend(demo_channels_ctx_commands(app))
    return cmds


def demo_matrix_indicator_commands(app: PunrApplication) -> list[str]:
    """Legacy ``matrixDemoIndicators`` pattern for the visible page."""
    from .hmi_commands import set_pic, vis

    page = "groups" if app.matrix_kind == MatrixKind.GROUPS else "channels"
    cmds: list[str] = []
    groups = app.matrix_kind == MatrixKind.GROUPS
    for j in range(30):
        if groups and j >= 28:
            continue
        if not groups:
            pic = PIC_IND_MIXED if j % 4 == 1 else PIC_IND_ON
        elif j % 5 == 2:
            pic = PIC_IND_MIXED
        else:
            pic = PIC_IND_ON
        cmds.append(vis(f"{page}.p{j}", 1))
        cmds.append(set_pic(f"{page}.p{j}", pic))
    return cmds


def demo_hmi_commands(app: PunrApplication) -> list[str]:
    """Serial instruction lines documented in ``host/README.md`` (page.component)."""
    cmds: list[str] = []
    cmds.extend(demo_catalog_commands())
    cmds.extend(demo_settings_commands())
    cmds.extend(demo_groups_shell_commands(app))
    return cmds