#ifndef RESOURCE_H
#define RESOURCE_H

// App Icon (用 1 避免与控件 ID 101 混淆)
#define IDI_APPICON 1

// Timer IDs
#define IDT_TIMER_CHECK_IDLE 2001
#define IDT_TIMER_CHECK_TIMED_SHUTDOWN 2002
#define IDT_TIMER_SHUTDOWN_COUNTDOWN 2003
#define IDT_TIMER_UPDATE_STATUS 2004

// GUI Control IDs
#define IDC_CHK_AUTORUN             100
#define IDC_CHK_TIMED_SHUTDOWN      101
#define IDC_EDIT_SHUTDOWN_HOUR      102
#define IDC_EDIT_SHUTDOWN_MINUTE    103
#define IDC_CHK_IDLE_SHUTDOWN       104
#define IDC_EDIT_IDLE_MINUTES       105
#define IDC_EDIT_COUNTDOWN_SECONDS  106
#define IDC_CHK_HIDE_MAIN_WINDOW    108
#define IDC_BTN_SAVE_SETTINGS       109
#define IDC_BTN_SHUTDOWN_NOW        110
#define IDC_BTN_EXIT_APP            112
#define IDC_BTN_HIDE_PROGRAM        113
#define IDC_CHK_SHOW_TRAY_ICON      114
#define IDC_STATIC_STATUS           115

// Tray Context Menu IDs
#define IDM_TRAY_SHOW_MAIN          3001
#define IDM_TRAY_SHUTDOWN_NOW       3002
#define IDM_TRAY_CANCEL_SHUTDOWN    3003
#define IDM_TRAY_EXIT               3004

// String IDs (本地化字符串表，见 resources/resource.rc STRINGTABLE)
#define IDS_APP_TITLE               1000
#define IDS_APP_VERSION             1001
#define IDS_TRAY_SHOW_MAIN          1002
#define IDS_TRAY_SHUTDOWN_NOW       1003
#define IDS_TRAY_CANCEL             1004
#define IDS_TRAY_EXIT               1005
#define IDS_FMT_HOURS_MIN           1006
#define IDS_FMT_MINS                1007
#define IDS_STATUS_TIMED_ON         1008
#define IDS_STATUS_TIMED_OFF        1009
#define IDS_STATUS_IDLE_ON          1010
#define IDS_STATUS_IDLE_OFF         1011
#define IDS_STATUS_COUNTDOWN_ON     1012
#define IDS_STATUS_COUNTDOWN_OFF    1013
#define IDS_LABEL_AUTORUN           1014
#define IDS_LABEL_ENABLED           1015
#define IDS_LABEL_TIMED             1016
#define IDS_LABEL_IDLE              1017
#define IDS_LABEL_MINUTES           1018
#define IDS_LABEL_COUNTDOWN         1019
#define IDS_LABEL_SECONDS           1020
#define IDS_LABEL_HIDE              1021
#define IDS_LABEL_YES               1022
#define IDS_LABEL_TRAY              1023
#define IDS_BTN_SAVE                1024
#define IDS_BTN_HIDE                1025
#define IDS_STATUS_READY            1026
#define IDS_MSG_HIDE_TRAY_CONFLICT  1027
#define IDS_TITLE_HINT              1028
#define IDS_FMT_SAVE_FAIL           1029
#define IDS_TITLE_SAVE_FAIL         1030
#define IDS_MSG_AUTORUN_FAIL        1031
#define IDS_TITLE_WARNING           1032
#define IDS_MSG_SAVED               1033
#define IDS_MSG_MINIMIZED           1034
#define IDS_MSG_UNHANDLED           1035
#define IDS_TITLE_ERROR             1036
#define IDS_HELP_TEXT               1037
#define IDS_TITLE_HELP              1038
#define IDS_TITLE_ABOUT             1039
#define IDS_ERR_NO_PATH             1040
#define IDS_TITLE_START_FAIL        1041
#define IDS_ERR_NO_DIR              1042
#define IDS_ERR_NO_CONFIG_PATH      1043
#define IDS_FMT_MUTEX_FAIL          1044
#define IDS_ERR_REGISTER_MAIN       1045
#define IDS_ERR_REGISTER_HIDDEN     1046
#define IDS_ERR_CREATE_HIDDEN       1047
#define IDS_ERR_CREATE_MAIN         1048
#define IDS_MSG_SHUTDOWN_REASON     1049
#define IDS_MSG_NO_SYSDIR           1050
#define IDS_TITLE_SHUTDOWN_FAIL     1051
#define IDS_MSG_CMD_TOO_LONG        1052
#define IDS_FMT_CREATEPROC_FAIL     1053
#define IDS_MSG_SHUTDOWN_TIMEOUT    1054
#define IDS_FMT_SHUTDOWN_EXIT       1055
#define IDS_MSG_IDLE_INVALID        1056
#define IDS_TITLE_ERROR_SHORT       1057
#define IDS_MSG_TIMED_INVALID       1058
#define IDS_FMT_CONFIG_CREATE_FAIL  1059
#define IDS_TITLE_CONFIG_FAIL       1060
#define IDS_BTN_SHUTDOWN_NOW        1061
#define IDS_BTN_EXIT                1062
#define IDS_FMT_STATUS_LINES        1063
#define IDS_LABEL_COLON             1064

#endif // RESOURCE_H
