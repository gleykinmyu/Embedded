#pragma once

// NIS tokens without separators. Paths retain pointers to static storage.
namespace nex::nis::verb {
inline constexpr char add[] = "add";
inline constexpr char addt[] = "addt";
inline constexpr char cali[] = "cali";
inline constexpr char cfgpio[] = "cfgpio";
inline constexpr char cir[] = "cir";
inline constexpr char cirs[] = "cirs";
inline constexpr char cle[] = "cle";
inline constexpr char click[] = "click";
inline constexpr char close[] = "close";
inline constexpr char cls[] = "cls";
inline constexpr char connect[] = "connect";
inline constexpr char deldir[] = "deldir";
inline constexpr char delfile[] = "delfile";
inline constexpr char draw[] = "draw";
inline constexpr char fill[] = "fill";
inline constexpr char find[] = "find";
inline constexpr char finddir[] = "finddir";
inline constexpr char findfile[] = "findfile";
inline constexpr char get[] = "get";
inline constexpr char line[] = "line";
inline constexpr char move[] = "move";
inline constexpr char newdir[] = "newdir";
inline constexpr char newfile[] = "newfile";
inline constexpr char open[] = "open";
inline constexpr char page[] = "page";
inline constexpr char pic[] = "pic";
inline constexpr char picq[] = "picq";
inline constexpr char play[] = "play";
inline constexpr char printh[] = "printh";
inline constexpr char rdfile[] = "rdfile";
inline constexpr char read[] = "read";
inline constexpr char redir[] = "redir";
inline constexpr char ref[] = "ref";
inline constexpr char ref_star[] = "ref_star";
inline constexpr char ref_stop[] = "ref_stop";
inline constexpr char refile[] = "refile";
inline constexpr char repo[] = "repo";
inline constexpr char rept[] = "rept";
inline constexpr char rest[] = "rest";
inline constexpr char sendme[] = "sendme";
inline constexpr char setlayer[] = "setlayer";
inline constexpr char touch_j[] = "touch_j";
inline constexpr char tsw[] = "tsw";
inline constexpr char twfile[] = "twfile";
inline constexpr char vis[] = "vis";
inline constexpr char wepo[] = "wepo";
inline constexpr char wept[] = "wept";
inline constexpr char whmi_wri[] = "whmi-wri";
inline constexpr char write[] = "write";
inline constexpr char xpic[] = "xpic";
inline constexpr char xstr[] = "xstr";
} // namespace nex::nis::verb

namespace nex::nis::var {
inline constexpr char addr[] = "addr";
inline constexpr char audio0[] = "audio0";
inline constexpr char audio1[] = "audio1";
inline constexpr char baud[] = "baud";
inline constexpr char bauds[] = "bauds";
inline constexpr char bkcmd[] = "bkcmd";
inline constexpr char dim[] = "dim";
inline constexpr char dims[] = "dims";
inline constexpr char dp[] = "dp";
inline constexpr char eq0[] = "eq0";
inline constexpr char eq1[] = "eq1";
inline constexpr char eq2[] = "eq2";
inline constexpr char eq3[] = "eq3";
inline constexpr char eq4[] = "eq4";
inline constexpr char eq5[] = "eq5";
inline constexpr char eq6[] = "eq6";
inline constexpr char eq7[] = "eq7";
inline constexpr char eq8[] = "eq8";
inline constexpr char eq9[] = "eq9";
inline constexpr char eqh[] = "eqh";
inline constexpr char eql[] = "eql";
inline constexpr char eqm[] = "eqm";
inline constexpr char pio0[] = "pio0";
inline constexpr char pio1[] = "pio1";
inline constexpr char pio2[] = "pio2";
inline constexpr char pio3[] = "pio3";
inline constexpr char pio4[] = "pio4";
inline constexpr char pio5[] = "pio5";
inline constexpr char pio6[] = "pio6";
inline constexpr char pio7[] = "pio7";
inline constexpr char pwm4[] = "pwm4";
inline constexpr char pwm5[] = "pwm5";
inline constexpr char pwm6[] = "pwm6";
inline constexpr char pwm7[] = "pwm7";
inline constexpr char pwmf[] = "pwmf";
inline constexpr char recmod[] = "recmod";
inline constexpr char rtc0[] = "rtc0";
inline constexpr char rtc1[] = "rtc1";
inline constexpr char rtc2[] = "rtc2";
inline constexpr char rtc3[] = "rtc3";
inline constexpr char rtc4[] = "rtc4";
inline constexpr char rtc5[] = "rtc5";
inline constexpr char rtc6[] = "rtc6";
inline constexpr char sendxy[] = "sendxy";
#define NEX_SLEEP_NAME "sleep"
inline constexpr char sleep[] = NEX_SLEEP_NAME;
inline constexpr char spax[] = "spax";
inline constexpr char spay[] = "spay";
inline constexpr char sys0[] = "sys0";
inline constexpr char sys1[] = "sys1";
inline constexpr char sys2[] = "sys2";
inline constexpr char tch0[] = "tch0";
inline constexpr char tch1[] = "tch1";
inline constexpr char tch2[] = "tch2";
inline constexpr char tch3[] = "tch3";
inline constexpr char thc[] = "thc";
inline constexpr char thdra[] = "thdra";
inline constexpr char thsp[] = "thsp";
inline constexpr char thup[] = "thup";
inline constexpr char ussp[] = "ussp";
inline constexpr char usup[] = "usup";
inline constexpr char volume[] = "volume";
inline constexpr char wup[] = "wup";
} // namespace nex::nis::var

namespace nex::nis {
inline constexpr char sleep[] = NEX_SLEEP_NAME "=1";
inline constexpr char wake[] = NEX_SLEEP_NAME "=0";
#undef NEX_SLEEP_NAME
}
