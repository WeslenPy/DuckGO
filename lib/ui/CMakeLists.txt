SET(SOURCES screens/ui_LogoScreen.c
    screens/ui_WIFIScreen.c
    screens/ui_HomeScreen.c
    screens/ui_MusicScreen.c
    screens/ui_WIFIListenerScreen.c
    screens/ui_WIFILoadedScreen.c
    screens/ui_GIFScreen.c
    screens/ui_GIFLoadedScreen.c
    ui.c
    components/ui_comp_hook.c
    ui_helpers.c
    ui_events.c
    images/ui_img_676472322.c
    images/ui_img_700925266.c
    images/ui_img_headphones_png.c
    images/ui_img_1869028062.c
    images/ui_img_orbit_png.c
    images/ui_img_281290673.c
    images/ui_img_1330499080.c
    images/ui_img_play_png.c
    images/ui_img_pause_png.c)

add_library(ui ${SOURCES})
