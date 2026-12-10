#pragma once

#define IDI_APP        1
#define IDR_FLOAT_JS   101
#define IDR_HOME_HTML  102
#define IDR_PLAYER_HTML 104
#define IDR_YTHOME_HTML 105
#ifdef FLOAT_SELFTEST
#define IDR_TEST_HTML  103
#endif

// Menu commands
#define IDM_OPENURL      1001
#define IDM_PASTEURL     1002
#define IDM_HOME         1003
#define IDM_BACK         1004
#define IDM_FORWARD      1005
#define IDM_RELOAD       1006
#define IDM_FIT          1010
#define IDM_TOPMOST      1011
#define IDM_ASPECT       1012
#define IDM_MUTE         1013
#define IDM_CLICKTHROUGH 1014
#define IDM_FULLSCREEN   1015
#define IDM_FS_MONITOR   1016
#define IDM_YT_SWITCH    1017  /* player page <-> watch page */
#define IDM_SETTINGS     1020
#define IDM_EXIT         1021
#define IDM_NONE         1030  /* consumed key, nothing to do */
#define IDM_ESCAPE       1031
#define IDM_OPACITY_UP   1032
#define IDM_OPACITY_DOWN 1033
#define IDM_GROW         1034
#define IDM_SHRINK       1035
#define IDM_APPLY_ASPECT 1036
#define IDM_NAV_PENDING  1037
#define IDM_VR_TOGGLE    1038
#define IDM_VR_RECENTER  1039
#define IDM_VR_START     1040
#define IDM_UPDATE       1041  /* open the newer release's page */
#define IDM_VR_WAIT      1042  /* VR on, without starting SteamVR */
#define IDM_HOME_SITES   1043  /* StartPage: the [Sites] list or YouTube's light page */
#define IDM_DISCORD      1044  /* the Discord window: open it, or bring it to the front */
#define IDM_HANDOFF      1045  /* the Discord window: the queued links to the main window */
#define IDM_VR_BENCH     1046  /* G-0: measure what Float costs the game in VR */
#define IDM_DESKTOP      1047  /* FloatVR: the window on the desktop too while in VR (or off the screens again) */
#define IDM_OPACITY_0    1100  /* +0..7  -> 100%,90%..30% */
#define IDM_CORNER_0     1120  /* +0..3  -> TL,TR,BL,BR */
#define IDM_SIZE_0       1130  /* +0..3  -> S,M,L,XL */
#define IDM_SITE_0       1200  /* +0..99 -> Config::sites */

// System menu (low 4 bits must be zero)
#define IDM_SYS_CLICKTHROUGH 0x0110
#define IDM_SYS_TOPMOST      0x0120
#define IDM_SYS_RESETPOS     0x0130
