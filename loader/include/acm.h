#pragma once

void acm_start();
void acm_stop();
void acm_poll();
bool acm_take_menu_redraw();
bool acm_take_cancel_autoboot();
bool acm_screen_owned();
void acm_close_screen();
