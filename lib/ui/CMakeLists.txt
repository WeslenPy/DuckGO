SET(SOURCES screens/ui_LogoScreen.c
    screens/ui_WIFIScreen.c
    ui.c
    components/ui_comp_hook.c
    ui_helpers.c
    ui_events.c
    images/ui_img_676472322.c)

add_library(ui ${SOURCES})
