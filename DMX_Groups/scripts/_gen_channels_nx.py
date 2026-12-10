from __future__ import annotations

from pathlib import Path

HEADER = '''include "../includes/touch.nx" partial
include "../includes/selection.nx" partial
include "../includes/events.nx" partial

// Channels demo (section 7.3). Page id 8 per app.toml order.
const CHANNELS_PAGE_ID = 2
const PIC_OBJ_NORM = 7
const PIC_OBJ_PRESS = 8
const PIC_OBJ_SEL = 9
const PIC_OBJ_SEL_PRESS = 10
const PIC_EMPTY_NORM = 29
const PIC_EMPTY_PRESS = 30
const PIC_PG_NORM = 37
const PIC_PG_PRESS = 38
const PIC_PG_ACTIVE = 39
const PIC_PG_ACTIVE_PRESS = 40
const PIC_IND_ON = 31
const PIC_IND_MIXED = 32

const CH_ALL = 0
const CH_GROUP = 1
const CH_EDIT_NAMES = 2
const CH_EDIT_MEMBERS = 3

function chDemoCtx():
  if (chMode.val == CH_GROUP) {
    tCtxTitle.txt = "Группа demo"
    vis bCtxBack, 1
  } else if (chMode.val == CH_EDIT_NAMES) {
    tCtxTitle.txt = "Имена каналов"
    vis bCtxBack, 0
  } else if (chMode.val == CH_EDIT_MEMBERS) {
    tCtxTitle.txt = "Состав группы"
    vis bCtxBack, 0
  } else {
    tCtxTitle.txt = "Все каналы"
    vis bCtxBack, 0
  }
  tCtxCount.txt = "rng " + sys0 + " m" + chMode.val

function chFillPgLabels():
  if (sys2 == 0) {
    bPg0.txt = "1-30"
    bPg1.txt = "31-60"
    bPg2.txt = "61-90"
    bPg3.txt = "91-120"
    bPg4.txt = "121-150"
    bPg5.txt = "151-180"
    bPg6.txt = "181-210"
    bPg7.txt = "211-240"
    vis bPg6, 1
    vis bPg7, 1
  } else {
    bPg0.txt = "241-270"
    bPg1.txt = "271-300"
    bPg2.txt = "301-330"
    bPg3.txt = "331-360"
    bPg4.txt = "361-390"
    bPg5.txt = "391-420"
    bPg6.txt = "421-450"
    bPg7.txt = "451-480"
    vis bPg6, 1
    vis bPg7, 1
  }
  j = sys2 * 8
  tmp = sys0 - j
  if (tmp < 0) {
    tmp = 0
  }
  if (tmp > 7) {
    tmp = 7
  }
  sel2SetIndex(tmp)

function chFillDemoCells():
  j = 0
  while (j < 30) {
    tmp = sys0 * 30 + j + 1
    covx tmp, gTmp.txt, 0, 0
    b[b0.id + j].txt = "  CH " + gTmp.txt + "\\r  имя"
    b[b0.id + j].pic = PIC_OBJ_NORM
    b[b0.id + j].pic2 = PIC_OBJ_PRESS
    j++
  }

function chDemoIndicators():
  j = 0
  while (j < 30) {
    tmp = p0.id + j
    if (j % 4 == 1) {
      b[tmp].pic = PIC_IND_MIXED
    } else {
      b[tmp].pic = PIC_IND_ON
    }
    vis tmp, 1
    j++
  }

function chApplyMode():
  vis bCmdRename, 0
  vis bCmdClearName, 0
  vis bCmdDoneNames, 0
  vis bCmdAll, 0
  vis bCmdSelected, 0
  vis bCmdReset, 0
  vis bCmdCancel, 0
  vis bCmdSave, 0
  if (chMode.val == CH_EDIT_NAMES) {
    vis bCmdRename, 1
    vis bCmdClearName, 1
    vis bCmdDoneNames, 1
    selClear()
    multiClear()
  } else if (chMode.val == CH_EDIT_MEMBERS) {
    vis bCmdAll, 1
    vis bCmdSelected, 1
    vis bCmdReset, 1
    vis bCmdCancel, 1
    vis bCmdSave, 1
    selClear()
    multiClear()
  } else {
    selClear()
    multiClear()
  }
  chDemoCtx()
  chFillDemoCells()

function touchAfterRelease(compId: number):
  if (chMode.val == CH_EDIT_NAMES) {
    selOnClick(compId - selAnchor.val)
  } else if (chMode.val == CH_EDIT_MEMBERS) {
    multiToggle(compId - selAnchor.val)
  }

on channels.load:
  sendme
  touchClearState()
  tCatalog.txt = "Каталог demo"
  if (chMode.val < 0 || chMode.val > 3) {
    chMode.val = CH_ALL
  }
  selAnchor.val = b0.id
  selInit(SEL_PIC, 30, PIC_OBJ_NORM, PIC_OBJ_PRESS, PIC_OBJ_SEL, PIC_OBJ_SEL_PRESS)
  sel2Anchor.val = bPg0.id
  sel2Init(SEL_PIC, 8, PIC_PG_NORM, PIC_PG_PRESS, PIC_PG_ACTIVE, PIC_PG_ACTIVE_PRESS)
  multiAnchor.val = b0.id
  multiInit(30)
  if (sys2 < 0) {
    sys2 = 0
  }
  if (sys0 < 0) {
    sys0 = 0
  }
  chFillPgLabels()
  chDemoIndicators()
  chApplyMode()

on bHome.up:
  page main

on bNavGrp.up:
  page groups

on bNavCh.up:
  page channels

on bSettings.up:
  page settings

on bLock.up:
  password.pwdReqId.val = 3
  password.pwdMinLen.val = 4
  password.pwdMaxLen.val = 8
  password.pwdReturnPage.val = CHANNELS_PAGE_ID
  password.pwdTitle.txt = ""
  page password

on tCtxCount.up:
  chMode.val = chMode.val + 1
  if (chMode.val > 3) {
    chMode.val = 0
  }
  chApplyMode()

on bCtxBack.up:
  chMode.val = CH_ALL
  chApplyMode()

on bCmdRename.up:
  if (selIndex.val >= 0) {
    keybdA.kbReqId.val = 50
    keybdA.loadpageid.val = CHANNELS_PAGE_ID
    keybdA.loadcmpid.val = b[b0.id + selIndex.val].id
    keybdA.kbReturnPage.val = CHANNELS_PAGE_ID
    page keybdA
  }

on bCmdClearName.up:
  msgbox.msgReqId.val = 51
  msgbox.msgTitle.txt = "Очистить имя"
  msgbox.msgBody.txt = "Demo: сброс имени канала"
  msgbox.msgIconType.val = 1
  msgbox.msgBtnCount.val = 2
  msgbox.msgBtn0.txt = "OK"
  msgbox.msgBtn1.txt = "Отмена"
  msgbox.msgDanger0.val = 0
  msgbox.msgDanger1.val = 0
  msgbox.msgDanger2.val = 0
  msgbox.msgReturnPage.val = CHANNELS_PAGE_ID
  page msgbox

on bCmdDoneNames.up:
  chMode.val = CH_ALL
  chApplyMode()

on bCmdAll.up:
  multiSetMask(-1)

on bCmdSelected.up:
  chMode.val = CH_GROUP
  chApplyMode()

on bCmdReset.up:
  multiClear()

on bCmdCancel.up:
  chMode.val = CH_ALL
  chApplyMode()

on bCmdSave.up:
  sendSelectionEvent(multiMask.val)

on bPgPrev.up:
  if (sys2 > 0) {
    sys2--
    sys0 = sys2 * 8
    chFillPgLabels()
    chFillDemoCells()
  }

on bPgNext.up:
  if (sys2 < 1) {
    sys2++
    sys0 = sys2 * 8
    chFillPgLabels()
    chFillDemoCells()
  }

'''

FOOTER_PG = """
on bPg{i}.up:
  sys0 = sys2 * 8 + {i}
  sel2SetIndex({i})
  chFillDemoCells()

"""


def main() -> None:
    parts = [HEADER]
    for i in range(8):
        parts.append(FOOTER_PG.format(i=i))
    out = Path(__file__).resolve().parents[1] / "Новая папка/pages/channels.nx"
    out.write_text("".join(parts), encoding="utf-8")
    print("wrote", out)


if __name__ == "__main__":
    main()