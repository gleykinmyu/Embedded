from pathlib import Path

import gen_punr_groups_toml as g

HEAD = r'''include "../includes/touch.nx" partial
include "../includes/selection.nx" partial

// Groups demo (section 7.2). Page id 9 per app.toml order.
const GROUP_PAGE_ID = 9
const PIC_OBJ_NORM = 7
const PIC_OBJ_PRESS = 8
const PIC_OBJ_SEL = 9
const PIC_OBJ_SEL_PRESS = 10
const PIC_EMPTY_NORM = 29
const PIC_EMPTY_PRESS = 30
const PIC_IND_ON = 31
const PIC_IND_MIXED = 32
const PIC_PG_NORM = 37
const PIC_PG_PRESS = 38
const PIC_PG_ACTIVE = 39
const PIC_PG_ACTIVE_PRESS = 40

function grpDemoCtx():
  tCountOn.txt = "ON: 12"
  tCountMixed.txt = "MIX: 3"
  if (editMode.val != 0 && selIndex.val >= 0) {
    tCountSel.txt = "SEL: 1"
  } else {
    tCountSel.txt = "SEL: 0"
  }

function grpFillDemoCells():
  j = 0
  while (j < 30) {
    tmp = sys1 * 30 + j + 1
    covx tmp, gTmp.txt, 0, 0
    if (j == 28 || j == 29) {
      if (editMode.val != 0) {
        b[b0.id + j].txt = "  +\r  "
        b[b0.id + j].pic = PIC_EMPTY_NORM
        b[b0.id + j].pic2 = PIC_EMPTY_PRESS
        vis p[j], 0
      } else {
        b[b0.id + j].txt = "  " + gTmp.txt + "\r  grp"
        b[b0.id + j].pic = PIC_OBJ_NORM
        b[b0.id + j].pic2 = PIC_OBJ_PRESS
        vis p[j], 1
      }
    } else {
      b[b0.id + j].txt = "  " + gTmp.txt + "\r  grp"
      if (editMode.val == 0) {
        vis p[j], 1
      }
    }
    j++
  }

function grpApplyEditMode():
  if (editMode.val != 0) {
    vis bCmdCreate, 1
    vis bCmdRename, 1
    vis bCmdDelete, 1
    vis bCmdCopy, 1
    vis bCmdDone, 1
    bEditMode.bco = CLR_SELECTED
    bEditMode.bco2 = CLR_SELECTED_PRESSED
  } else {
    vis bCmdCreate, 0
    vis bCmdRename, 0
    vis bCmdDelete, 0
    vis bCmdCopy, 0
    vis bCmdDone, 0
    bEditMode.bco = CLR_ACTION
    bEditMode.bco2 = CLR_PRESSED
    selClear()
  }
  grpFillDemoCells()
  grpDemoCtx()

function grpDemoIndicators():
  j = 0
  while (j < 28) {
    if (j % 5 == 2) {
      p[j].pic = PIC_IND_MIXED
    } else {
      p[j].pic = PIC_IND_ON
    }
    vis p[j], 1
    j++
  }

on group.load:
  sendme
  touchClearState()
  tCatalog.txt = "Каталог demo"
  editMode.val = 0
  selAnchor.val = b0.id
  selInit(SEL_PIC, 30, PIC_OBJ_NORM, PIC_OBJ_PRESS, PIC_OBJ_SEL, PIC_OBJ_SEL_PRESS)
  sel2Anchor.val = bPg0.id
  sel2Init(SEL_PIC, 8, PIC_PG_NORM, PIC_PG_PRESS, PIC_PG_ACTIVE, PIC_PG_ACTIVE_PRESS)
  sel2SetIndex(0)
  sys1 = 0
  j = 0
  while (j < 8) {
    covx j + 1, b[bPg0.id + j].txt, 0, 0
    j++
  }
  grpDemoIndicators()
  grpApplyEditMode()

function touchAfterRelease(compId: number):
  if (editMode.val != 0) {
    selOnClick(compId - selAnchor.val)
    grpDemoCtx()
  }

on bHome.up:
  page main

on bNavCh.up:
  page channels

on bNavGrp.up:
  page group

on bSettings.up:
  page settings

on tCatalog.up:
  page catalogs

on bLock.up:
  password.pwdReqId.val = 2
  password.pwdMinLen.val = 4
  password.pwdMaxLen.val = 8
  password.pwdReturnPage.val = GROUP_PAGE_ID
  password.pwdTitle.txt = ""
  page password

on bEditMode.up:
  if (editMode.val == 0) {
    editMode.val = 1
  } else {
    editMode.val = 0
  }
  grpApplyEditMode()

on bCmdCreate.up:
  sendTouchExtended(GROUP_PAGE_ID, bCmdCreate.id, 0)

on bCmdRename.up:
  sendTouchExtended(GROUP_PAGE_ID, bCmdRename.id, 0)

on bCmdDelete.up:
  sendTouchExtended(GROUP_PAGE_ID, bCmdDelete.id, 0)

on bCmdCopy.up:
  sendTouchExtended(GROUP_PAGE_ID, bCmdCopy.id, 0)

on bCmdDone.up:
  editMode.val = 0
  grpApplyEditMode()
  sendTouchExtended(GROUP_PAGE_ID, bCmdDone.id, 0)

on bPgPrev.up:
  if (sys1 > 0) {
    sys1--
    sel2SetIndex(sys1)
    grpFillDemoCells()
  }

on bPgNext.up:
  if (sys1 < 7) {
    sys1++
    sel2SetIndex(sys1)
    grpFillDemoCells()
  }

'''

TAIL = ""


def main() -> None:
    root = Path(__file__).resolve().parents[1]
    nx = root / "Новая папка" / "pages" / "group.nx"
    body = HEAD + g.touch_handlers_nx() + g.pagination_handlers_nx() + TAIL
    nx.write_text(body, encoding="utf-8")
    print(f"wrote {nx} ({len(body)} bytes)")


if __name__ == "__main__":
    main()