/*
 * Copyright (c) 2026 Cambridge State Machines
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies
 * or substantial portions of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
 * PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
 * OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/m5stack_tab5.h"
#include <dirent.h>
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "sys/stat.h"

/* DEFINES */

typedef struct {
    lv_display_t *display;
    lv_indev_t *touchpad;
    lv_obj_t *scr_main;
    lv_obj_t *scr_file_explorer_dialog;
    lv_obj_t *scr_text_input_dialog;
    char current_directory_path[128];
    char current_open_file_path[384]; // directory path and filename concatenated, sizeof d_name property of dirent struct is 256 bytes
} UI;

#define SCR_MAIN_PADDING 4
#define SCR_MAIN_MENU_WIDTH 100
#define SCR_MAIN_MENU_HEIGHT 60
#define SCR_MAIN_MENU_LIST_MAX_HEIGHT 500
#define SCR_MAIN_KEYBOARD_HEIGHT 360
#define SCR_MAIN_LABEL_PATH_PADDING 12
#define SCR_FILE_EXPLORER_DIALOG_BUTTON_WIDTH 175
#define SCR_FILE_EXPLORER_DIALOG_TABLE_HEADING_HEIGHT 80
#define SCR_FILE_EXPLORER_DIALOG_TABLES_COLUMN_0_WIDTH 50

#define MAIN_BG_COLOR 0x102028
#define TEXTAREA_BG_COLOR 0x204E58
#define BORDER_COLOR 0xFFFFFF
#define FONT_COLOR 0xFFFFFF
#define CURSOR_COLOR 0xFFFFFF

/* GLOBAL VARIABLES */

const char *scr_main_menu_options = LV_SYMBOL_FILE "  New...\n" LV_SYMBOL_EDIT "  Open...\n" LV_SYMBOL_SAVE "  Save\n" LV_SYMBOL_CLOSE "  Close";

UI ui;

/* FUNCTION PROTOTYPES */

uint32_t get_file_size(FILE *);
char *get_file_contents(const char *);
void mount_sdcard(void);
void new_file(void);
void save_file(void);
void close_file(void);
bool is_backspace_key(lv_keyboard_mode_t, uint32_t);

void ui_init(void);
lv_display_t *get_display(void);
lv_indev_t *get_touchpad(void);
lv_obj_t *get_scr_main(void);
lv_obj_t *get_scr_file_explorer_dialog(void);
lv_obj_t *get_scr_text_input_dialog(void);
static void scr_main_menu_value_changed_event_cb(lv_event_t *);
static void scr_main_button_rotate_clicked_event_cb(lv_event_t *);
static void scr_main_keyboard_value_changed_event_cb(lv_event_t *);
static void scr_main_textarea_event_cb(lv_event_t *);
static void scr_file_explorer_dialog_table_data_value_changed_event_cb(lv_event_t *);
static void scr_file_explorer_dialog_button_delete_clicked_event_cb(lv_event_t *);
static void scr_file_explorer_dialog_button_open_clicked_event_cb(lv_event_t *);
static void scr_file_explorer_dialog_button_cancel_clicked_event_cb(lv_event_t *);
static void scr_text_input_dialog_button_cancel_clicked_event_cb(lv_event_t *);
static void scr_text_input_dialog_button_accept_clicked_event_cb(lv_event_t *);
static void scr_text_input_dialog_keyboard_value_changed_event_cb(lv_event_t *);
static void scr_text_input_dialog_textarea_event_cb(lv_event_t *);
static void ui_update(bool, bool, bool, bool, bool);
void ui_scr_file_explorer_dialog_populate(void);

/* UTILITY FUNCTIONS */

uint32_t get_file_size(FILE *file)
{
    uint32_t file_size = 0;
    fseek(file, 0, SEEK_END);
    file_size = ftell(file);
    rewind(file);
    return file_size;
}

char *get_file_contents(const char *file_path)
{
    char *buffer = NULL;
    uint32_t file_size;
    size_t fread_result = 0;
    FILE *file = fopen(file_path, "r");

    if (file) {
        file_size = get_file_size(file); // file_size may be 0
        buffer = malloc(file_size + 1); // add byte for null terminator
        if (buffer) {
            memset(buffer, 0, file_size + 1); // zero the buffer
            if (file_size > 0) { // file not empty
                fread_result = fread(buffer, 1, file_size, file); // read whole file contents into buffer
                fclose(file);
                if (fread_result == file_size) { // success, number of bytes read is equal to file_size
                    return buffer; // return filled buffer as null terminated string
                } else { // failure, number of bytes read not is equal to file_size
                    free(buffer); // free resources, function will return null
                    printf("Failed to read file: %s\n", file_path);
                }
            } else { // file is empty
                fclose(file); // nothing to read
                return buffer; // return buffer as null terminated empty string
            }
        } else {
            fclose(file);
            printf("Failed to allocate memory for file buffer: %s\n", file_path); // failure to allocate memory, function will return null
        }
    } else {
        printf("Failed to open file: %s\n", file_path); // failure to open file, function will return null
    }
    return NULL;
}

void mount_sdcard()
{
    esp_err_t err = bsp_sdcard_mount();

    if (err != ESP_OK) {
        printf("SD card mounting failure\n");
    }
}

void new_file()
{
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);
    lv_obj_t *scr_text_input_dialog_textarea = lv_obj_get_child(ui.scr_text_input_dialog, 3);

    lv_textarea_set_text(scr_text_input_dialog_textarea, (const char*)ui.current_directory_path); // pre-populate text input dialog textarea with current directory path 

    ui_update(true, true, lv_obj_has_flag(scr_main_textarea, LV_OBJ_FLAG_HIDDEN), true, false); // show text input dialog
}

void save_file()
{
    size_t fwrite_result = 0;
    FILE *file = NULL;
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);

    if (strlen(ui.current_open_file_path) > 0) {
        file = fopen(ui.current_open_file_path, "w");
        if (file) {
            fwrite_result = fwrite(lv_textarea_get_text(scr_main_textarea), 1, strlen(lv_textarea_get_text(scr_main_textarea)), file); // write contents of textarea into current file, overwriting file contents
            fclose(file); 
            if (fwrite_result != strlen(lv_textarea_get_text(scr_main_textarea))) { // error message if the number of bytes written to the file does not correspond to the size of text in the textarea
                printf("Failed to write to file: %s\n", ui.current_open_file_path);
            }
        } else {
            printf("Failed to open file for writing: %s\n", ui.current_open_file_path);
        }
    } else {
        printf("No file is selected\n");
    }
}

void close_file()
{
    lv_obj_t *scr_main_label_file_path = lv_obj_get_child(ui.scr_main, 1);
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);

    memset(ui.current_open_file_path, 0, sizeof(ui.current_open_file_path)); // set current_open_file_path path to ""
    lv_label_set_text(scr_main_label_file_path, ""); // clear displayed file path
    lv_textarea_set_text(scr_main_textarea, ""); // clear textarea
    ui_update(false, true, true, true, true);
}

bool is_backspace_key(lv_keyboard_mode_t keyboard_mode, uint32_t selected_button)
{
    // the selected_button value of the lvgl keyboard can be different depending on the keyboard_mode
    // this function returns true if the reported selected_button and keyboard_mode values correspond to the backspace key, and false otherwise

    if (((keyboard_mode == LV_KEYBOARD_MODE_TEXT_UPPER || keyboard_mode == LV_KEYBOARD_MODE_TEXT_LOWER) && selected_button == 11) || (keyboard_mode == LV_KEYBOARD_MODE_SPECIAL && selected_button == 10)) {
        return true;
    }

    return false;
}

/* UI FUNCTIONS */

void ui_init()
{
    ui.display = get_display(); // init display
    ui.touchpad = get_touchpad(); // init touchpad

    ui.scr_main = get_scr_main(); // init screens
    ui.scr_file_explorer_dialog = get_scr_file_explorer_dialog();
    ui.scr_text_input_dialog = get_scr_text_input_dialog();

    sprintf(ui.current_directory_path, BSP_SD_MOUNT_POINT "/"); // BSP_SD_MOUNT_POINT == "/sdcard"

    bsp_display_brightness_set(50);
}

lv_display_t *get_display()
{
    lv_display_t *display = bsp_display_start();

    if (display == NULL) {
        printf("Display initialisation failure\n");
        return NULL;
    }

    return display;
}

lv_indev_t *get_touchpad()
{
    lv_indev_t *touchpad = bsp_display_get_input_dev();

    if (touchpad == NULL) {
        printf("Touchpad initialisation failure\n");
        return NULL;
    }

    return touchpad;
}

lv_obj_t *get_scr_main()
{
    /* STYLES */

    static lv_style_t scr_main_style_main;
    lv_style_init(&scr_main_style_main);
    lv_style_set_border_width(&scr_main_style_main, 0);
    lv_style_set_shadow_width(&scr_main_style_main, 0);
    lv_style_set_radius(&scr_main_style_main, 0);
    lv_style_set_bg_color(&scr_main_style_main, lv_color_hex(MAIN_BG_COLOR));
    lv_style_set_text_color(&scr_main_style_main, lv_color_hex(FONT_COLOR));
    lv_style_set_text_font(&scr_main_style_main, &lv_font_montserrat_32);

    static lv_style_t scr_main_style_base;
    lv_style_init(&scr_main_style_base);
    lv_style_set_pad_all(&scr_main_style_base, SCR_MAIN_PADDING);

    static lv_style_t scr_main_style_label_file_path;
    lv_style_init(&scr_main_style_label_file_path);
    lv_style_set_pad_top(&scr_main_style_label_file_path, SCR_MAIN_LABEL_PATH_PADDING);
    lv_style_set_pad_left(&scr_main_style_label_file_path, SCR_MAIN_LABEL_PATH_PADDING);

    static lv_style_t scr_main_style_keyboard;
    lv_style_init(&scr_main_style_keyboard);
    lv_style_set_text_font(&scr_main_style_keyboard, &lv_font_montserrat_32);

    static lv_style_t scr_main_style_text;
    lv_style_init(&scr_main_style_text);
    lv_style_set_bg_color(&scr_main_style_text, lv_color_hex(TEXTAREA_BG_COLOR));

    static lv_style_t scr_main_style_text_cursor;
    lv_style_init(&scr_main_style_text_cursor);
    lv_style_set_border_color(&scr_main_style_text_cursor, lv_color_hex(CURSOR_COLOR));

    static lv_style_t scr_main_style_menu_list;
    lv_style_init(&scr_main_style_menu_list);
    lv_style_set_border_width(&scr_main_style_menu_list, 1);
    lv_style_set_border_color(&scr_main_style_menu_list, lv_color_hex(BORDER_COLOR));
    lv_style_set_max_height(&scr_main_style_menu_list, SCR_MAIN_MENU_LIST_MAX_HEIGHT);

    /* BASE */

    lv_obj_t *scr_main_base = lv_obj_create(lv_scr_act());
    lv_obj_set_width(scr_main_base, lv_obj_get_width(lv_scr_act()));
    lv_obj_set_height(scr_main_base, lv_obj_get_height(lv_scr_act()));
    lv_obj_set_align(scr_main_base, LV_ALIGN_CENTER);
    lv_obj_add_style(scr_main_base, &scr_main_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_main_base, &scr_main_style_base, LV_PART_MAIN);
    lv_obj_remove_flag(scr_main_base, LV_OBJ_FLAG_SCROLLABLE);

    /* MENU */

    lv_obj_t *scr_main_menu = lv_dropdown_create(scr_main_base);
    lv_obj_set_width(scr_main_menu, SCR_MAIN_MENU_WIDTH);
    lv_obj_set_height(scr_main_menu, SCR_MAIN_MENU_HEIGHT);
    lv_obj_align(scr_main_menu, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_add_style(scr_main_menu, &scr_main_style_main, LV_PART_MAIN);
    lv_dropdown_set_text(scr_main_menu, LV_SYMBOL_LIST);
    lv_dropdown_set_options(scr_main_menu, scr_main_menu_options);
    lv_dropdown_set_selected_highlight(scr_main_menu, false);

    lv_obj_t *scr_main_menu_list = lv_dropdown_get_list(scr_main_menu);
    lv_obj_add_style(scr_main_menu_list, &scr_main_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_main_menu_list, &scr_main_style_main, LV_PART_ITEMS);
    lv_obj_add_style(scr_main_menu_list, &scr_main_style_menu_list, LV_PART_MAIN);

    /* FILE PATH LABEL */

    lv_obj_t *scr_main_label_file_path = lv_label_create(scr_main_base);
    lv_obj_set_width(scr_main_label_file_path, lv_obj_get_width(lv_scr_act()) - SCR_MAIN_MENU_WIDTH - SCR_MAIN_MENU_HEIGHT - 4 * SCR_MAIN_PADDING);
    lv_obj_set_height(scr_main_label_file_path, SCR_MAIN_MENU_HEIGHT);
    lv_obj_align(scr_main_label_file_path, LV_ALIGN_TOP_LEFT, SCR_MAIN_MENU_WIDTH + SCR_MAIN_PADDING, 0);
    lv_obj_add_style(scr_main_label_file_path, &scr_main_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_main_label_file_path, &scr_main_style_text, LV_PART_MAIN);
    lv_obj_add_style(scr_main_label_file_path, &scr_main_style_label_file_path, LV_PART_MAIN);
    lv_label_set_text(scr_main_label_file_path, "");

    /* ROTATE BUTTON */

    lv_obj_t *scr_main_button_rotate = lv_button_create(scr_main_base);
    lv_obj_set_width(scr_main_button_rotate, SCR_MAIN_MENU_HEIGHT);
    lv_obj_set_height(scr_main_button_rotate, SCR_MAIN_MENU_HEIGHT);
    lv_obj_align(scr_main_button_rotate, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_add_style(scr_main_button_rotate, &scr_main_style_main, LV_PART_MAIN);

    lv_obj_t *scr_main_button_rotate_label = lv_label_create(scr_main_button_rotate);
    lv_label_set_text(scr_main_button_rotate_label, LV_SYMBOL_LOOP);
    lv_obj_center(scr_main_button_rotate_label);

    /* KEYBOARD */

    lv_obj_t *scr_main_keyboard = lv_keyboard_create(scr_main_base);
    lv_obj_set_height(scr_main_keyboard, SCR_MAIN_KEYBOARD_HEIGHT);
    lv_obj_set_width(scr_main_keyboard, lv_obj_get_width(lv_scr_act()) - 2 * SCR_MAIN_PADDING);
    lv_obj_align(scr_main_keyboard, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_add_style(scr_main_keyboard, &scr_main_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_main_keyboard, &scr_main_style_keyboard, LV_PART_ITEMS);
    lv_obj_add_flag(scr_main_keyboard, LV_OBJ_FLAG_HIDDEN);

    /* TEXT AREA */

    lv_obj_t *scr_main_textarea = lv_textarea_create(scr_main_base);
    lv_obj_set_width(scr_main_textarea, lv_obj_get_width(lv_scr_act()) - 2 * SCR_MAIN_PADDING);
    lv_obj_set_height(scr_main_textarea, lv_obj_get_height(lv_scr_act()) - SCR_MAIN_MENU_HEIGHT - 2 * SCR_MAIN_PADDING);
    lv_obj_align(scr_main_textarea, LV_ALIGN_TOP_LEFT, 0, SCR_MAIN_MENU_HEIGHT);
    lv_obj_add_style(scr_main_textarea, &scr_main_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_main_textarea, &scr_main_style_text, LV_PART_MAIN);
    lv_obj_add_style(scr_main_textarea, &scr_main_style_text_cursor, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_add_flag(scr_main_textarea, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(scr_main_keyboard, scr_main_textarea);

    /* CALLBACK FUNCTIONS */

    lv_obj_add_event_cb(scr_main_menu, scr_main_menu_value_changed_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(scr_main_button_rotate, scr_main_button_rotate_clicked_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(scr_main_keyboard, scr_main_keyboard_value_changed_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(scr_main_textarea, scr_main_textarea_event_cb, LV_EVENT_ALL, NULL);

    /* MISCELLANEOUS */

    return scr_main_base;
}

lv_obj_t *get_scr_file_explorer_dialog()
{
    /* STYLES */

    static lv_style_t scr_file_explorer_dialog_style_main;
    lv_style_init(&scr_file_explorer_dialog_style_main);
    lv_style_set_border_width(&scr_file_explorer_dialog_style_main, 1);
    lv_style_set_border_color(&scr_file_explorer_dialog_style_main, lv_color_hex(MAIN_BG_COLOR));
    lv_style_set_shadow_width(&scr_file_explorer_dialog_style_main, 0);
    lv_style_set_radius(&scr_file_explorer_dialog_style_main, 0);
    lv_style_set_bg_color(&scr_file_explorer_dialog_style_main, lv_color_hex(MAIN_BG_COLOR));
    lv_style_set_text_color(&scr_file_explorer_dialog_style_main, lv_color_hex(FONT_COLOR));
    lv_style_set_text_font(&scr_file_explorer_dialog_style_main, &lv_font_montserrat_32);

    static lv_style_t scr_file_explorer_dialog_style_base;
    lv_style_init(&scr_file_explorer_dialog_style_base);
    lv_style_set_pad_all(&scr_file_explorer_dialog_style_base, SCR_MAIN_PADDING);

    static lv_style_t scr_file_explorer_dialog_style_label_path;
    lv_style_init(&scr_file_explorer_dialog_style_label_path);
    lv_style_set_border_width(&scr_file_explorer_dialog_style_label_path, 1);
    lv_style_set_border_color(&scr_file_explorer_dialog_style_label_path, lv_color_hex(BORDER_COLOR));
    lv_style_set_pad_top(&scr_file_explorer_dialog_style_label_path, SCR_MAIN_LABEL_PATH_PADDING);
    lv_style_set_pad_left(&scr_file_explorer_dialog_style_label_path, SCR_MAIN_LABEL_PATH_PADDING);

    static lv_style_t scr_file_explorer_dialog_style_buttons;
    lv_style_init(&scr_file_explorer_dialog_style_buttons);
    lv_style_set_border_width(&scr_file_explorer_dialog_style_buttons, 1);
    lv_style_set_border_color(&scr_file_explorer_dialog_style_buttons, lv_color_hex(BORDER_COLOR));

    /* BASE */

    lv_obj_t *scr_file_explorer_dialog_base = lv_obj_create(lv_scr_act());
    lv_obj_set_width(scr_file_explorer_dialog_base, lv_obj_get_width(lv_scr_act()));
    lv_obj_set_height(scr_file_explorer_dialog_base, lv_obj_get_height(lv_scr_act()));
    lv_obj_set_align(scr_file_explorer_dialog_base, LV_ALIGN_CENTER);
    lv_obj_add_style(scr_file_explorer_dialog_base, &scr_file_explorer_dialog_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_file_explorer_dialog_base, &scr_file_explorer_dialog_style_base, LV_PART_MAIN);
    lv_obj_remove_flag(scr_file_explorer_dialog_base, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(scr_file_explorer_dialog_base, LV_OBJ_FLAG_HIDDEN);

    /* LABEL PATH */

    lv_obj_t *scr_file_explorer_dialog_label_path = lv_label_create(scr_file_explorer_dialog_base);
    lv_obj_set_width(scr_file_explorer_dialog_label_path, lv_obj_get_width(lv_scr_act()) - 2 * SCR_MAIN_PADDING);
    lv_obj_set_height(scr_file_explorer_dialog_label_path, SCR_MAIN_MENU_HEIGHT);
    lv_obj_align(scr_file_explorer_dialog_label_path, LV_ALIGN_TOP_LEFT,  0, 0);
    lv_obj_add_style(scr_file_explorer_dialog_label_path, &scr_file_explorer_dialog_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_file_explorer_dialog_label_path, &scr_file_explorer_dialog_style_label_path, LV_PART_MAIN);
    lv_obj_remove_flag(scr_file_explorer_dialog_label_path, LV_OBJ_FLAG_SCROLLABLE);
    lv_label_set_text(scr_file_explorer_dialog_label_path, "");

    /* TABLE HEADING */

    lv_obj_t *scr_file_explorer_dialog_table_heading = lv_table_create(scr_file_explorer_dialog_base);
    lv_obj_set_width(scr_file_explorer_dialog_table_heading, lv_obj_get_width(lv_scr_act()) - 2 * SCR_MAIN_PADDING);
    lv_obj_set_height(scr_file_explorer_dialog_table_heading, SCR_FILE_EXPLORER_DIALOG_TABLE_HEADING_HEIGHT);
    lv_obj_add_style(scr_file_explorer_dialog_table_heading, &scr_file_explorer_dialog_style_main, LV_PART_ITEMS);
    lv_obj_align(scr_file_explorer_dialog_table_heading, LV_ALIGN_TOP_LEFT + SCR_MAIN_MENU_WIDTH + SCR_MAIN_PADDING, 0, SCR_MAIN_MENU_HEIGHT + SCR_MAIN_PADDING);
    lv_obj_remove_flag(scr_file_explorer_dialog_table_heading, LV_OBJ_FLAG_SCROLLABLE);

    lv_table_set_column_width(scr_file_explorer_dialog_table_heading, 0, SCR_FILE_EXPLORER_DIALOG_TABLES_COLUMN_0_WIDTH);
    lv_table_set_column_width(scr_file_explorer_dialog_table_heading, 1, (lv_obj_get_width(lv_scr_act()) - SCR_FILE_EXPLORER_DIALOG_TABLES_COLUMN_0_WIDTH) * 0.75);
    lv_table_set_column_width(scr_file_explorer_dialog_table_heading, 2, (lv_obj_get_width(lv_scr_act()) - SCR_FILE_EXPLORER_DIALOG_TABLES_COLUMN_0_WIDTH) * 0.25);
    lv_table_set_cell_value(scr_file_explorer_dialog_table_heading, 0, 0, LV_SYMBOL_UP);
    lv_table_set_cell_value(scr_file_explorer_dialog_table_heading, 0, 1, "Name");
    lv_table_set_cell_value(scr_file_explorer_dialog_table_heading, 0, 2, "Size");

    /* TABLE DATA */

    lv_obj_t *scr_file_explorer_dialog_table_data = lv_table_create(scr_file_explorer_dialog_base);
    lv_obj_set_width(scr_file_explorer_dialog_table_data, lv_obj_get_width(lv_scr_act()) - 2 * SCR_MAIN_PADDING);
    lv_obj_add_style(scr_file_explorer_dialog_table_data, &scr_file_explorer_dialog_style_main, LV_PART_ITEMS);
    lv_obj_align(scr_file_explorer_dialog_table_data, LV_ALIGN_TOP_LEFT, 0, SCR_MAIN_MENU_HEIGHT + SCR_FILE_EXPLORER_DIALOG_TABLE_HEADING_HEIGHT + 2 * SCR_MAIN_PADDING);

    lv_table_set_column_width(scr_file_explorer_dialog_table_data, 0, SCR_FILE_EXPLORER_DIALOG_TABLES_COLUMN_0_WIDTH);
    lv_table_set_column_width(scr_file_explorer_dialog_table_data, 1, (lv_obj_get_width(lv_scr_act()) - SCR_FILE_EXPLORER_DIALOG_TABLES_COLUMN_0_WIDTH) * 0.75);
    lv_table_set_column_width(scr_file_explorer_dialog_table_data, 2, (lv_obj_get_width(lv_scr_act()) - SCR_FILE_EXPLORER_DIALOG_TABLES_COLUMN_0_WIDTH) * 0.25);

    /* BUTTON DELETE */

    lv_obj_t *scr_file_explorer_dialog_button_delete = lv_button_create(scr_file_explorer_dialog_base);
    lv_obj_set_width(scr_file_explorer_dialog_button_delete, SCR_FILE_EXPLORER_DIALOG_BUTTON_WIDTH);
    lv_obj_set_height(scr_file_explorer_dialog_button_delete, SCR_MAIN_MENU_HEIGHT);
    lv_obj_align(scr_file_explorer_dialog_button_delete, LV_ALIGN_BOTTOM_RIGHT, -2 * SCR_FILE_EXPLORER_DIALOG_BUTTON_WIDTH - 2 * SCR_MAIN_PADDING, 0);
    lv_obj_add_style(scr_file_explorer_dialog_button_delete, &scr_file_explorer_dialog_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_file_explorer_dialog_button_delete, &scr_file_explorer_dialog_style_main, LV_PART_ITEMS);
    lv_obj_add_style(scr_file_explorer_dialog_button_delete, &scr_file_explorer_dialog_style_buttons, LV_PART_MAIN);

    lv_obj_t *scr_file_explorer_dialog_button_delete_label = lv_label_create(scr_file_explorer_dialog_button_delete);
    lv_label_set_text(scr_file_explorer_dialog_button_delete_label, "Delete");
    lv_obj_center(scr_file_explorer_dialog_button_delete_label);
    lv_obj_add_state(scr_file_explorer_dialog_button_delete, LV_STATE_DISABLED);

    /* BUTTON OPEN */

    lv_obj_t *scr_file_explorer_dialog_button_open = lv_button_create(scr_file_explorer_dialog_base);
    lv_obj_set_width(scr_file_explorer_dialog_button_open, SCR_FILE_EXPLORER_DIALOG_BUTTON_WIDTH);
    lv_obj_set_height(scr_file_explorer_dialog_button_open, SCR_MAIN_MENU_HEIGHT);
    lv_obj_align(scr_file_explorer_dialog_button_open, LV_ALIGN_BOTTOM_RIGHT, -SCR_FILE_EXPLORER_DIALOG_BUTTON_WIDTH - SCR_MAIN_PADDING, 0);
    lv_obj_add_style(scr_file_explorer_dialog_button_open, &scr_file_explorer_dialog_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_file_explorer_dialog_button_open, &scr_file_explorer_dialog_style_main, LV_PART_ITEMS);
    lv_obj_add_style(scr_file_explorer_dialog_button_open, &scr_file_explorer_dialog_style_buttons, LV_PART_MAIN);

    lv_obj_t *scr_file_explorer_dialog_button_open_label = lv_label_create(scr_file_explorer_dialog_button_open);
    lv_label_set_text(scr_file_explorer_dialog_button_open_label, "Open");
    lv_obj_center(scr_file_explorer_dialog_button_open_label);
    lv_obj_add_state(scr_file_explorer_dialog_button_open, LV_STATE_DISABLED);

    /* BUTTON CANCEL */

    lv_obj_t *scr_file_explorer_dialog_button_cancel = lv_button_create(scr_file_explorer_dialog_base);
    lv_obj_set_height(scr_file_explorer_dialog_button_cancel, SCR_MAIN_MENU_HEIGHT);
    lv_obj_set_width(scr_file_explorer_dialog_button_cancel, SCR_FILE_EXPLORER_DIALOG_BUTTON_WIDTH);
    lv_obj_align(scr_file_explorer_dialog_button_cancel, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_add_style(scr_file_explorer_dialog_button_cancel, &scr_file_explorer_dialog_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_file_explorer_dialog_button_cancel, &scr_file_explorer_dialog_style_main, LV_PART_ITEMS);
    lv_obj_add_style(scr_file_explorer_dialog_button_cancel, &scr_file_explorer_dialog_style_buttons, LV_PART_MAIN);

    lv_obj_t *scr_file_explorer_dialog_button_cancel_label = lv_label_create(scr_file_explorer_dialog_button_cancel);
    lv_label_set_text(scr_file_explorer_dialog_button_cancel_label, "Cancel");
    lv_obj_center(scr_file_explorer_dialog_button_cancel_label);

    /* CALLBACK FUNCTIONS */

    lv_obj_add_event_cb(scr_file_explorer_dialog_table_data, scr_file_explorer_dialog_table_data_value_changed_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(scr_file_explorer_dialog_button_delete, scr_file_explorer_dialog_button_delete_clicked_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(scr_file_explorer_dialog_button_open, scr_file_explorer_dialog_button_open_clicked_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(scr_file_explorer_dialog_button_cancel, scr_file_explorer_dialog_button_cancel_clicked_event_cb, LV_EVENT_CLICKED, NULL);

    /* MISCELLANEOUS */

    return scr_file_explorer_dialog_base;
}

lv_obj_t *get_scr_text_input_dialog()
{
    /* STYLES */

    static lv_style_t scr_text_input_dialog_style_main;
    lv_style_init(&scr_text_input_dialog_style_main);
    lv_style_set_border_width(&scr_text_input_dialog_style_main, 0);
    lv_style_set_border_color(&scr_text_input_dialog_style_main, lv_color_hex(BORDER_COLOR));
    lv_style_set_shadow_width(&scr_text_input_dialog_style_main, 0);
    lv_style_set_radius(&scr_text_input_dialog_style_main, 0);
    lv_style_set_bg_color(&scr_text_input_dialog_style_main, lv_color_hex(MAIN_BG_COLOR));
    lv_style_set_text_color(&scr_text_input_dialog_style_main, lv_color_hex(FONT_COLOR));
    lv_style_set_text_font(&scr_text_input_dialog_style_main, &lv_font_montserrat_32);

    static lv_style_t scr_text_input_dialog_style_base;
    lv_style_init(&scr_text_input_dialog_style_base);
    lv_style_set_pad_all(&scr_text_input_dialog_style_base, SCR_MAIN_PADDING);

    static lv_style_t scr_text_input_dialog_style_keyboard;
    lv_style_init(&scr_text_input_dialog_style_keyboard);
    lv_style_set_text_font(&scr_text_input_dialog_style_keyboard, &lv_font_montserrat_32);

    static lv_style_t scr_text_input_dialog_style_text;
    lv_style_init(&scr_text_input_dialog_style_text);
    lv_style_set_bg_color(&scr_text_input_dialog_style_text, lv_color_hex(TEXTAREA_BG_COLOR));
    lv_style_set_border_width(&scr_text_input_dialog_style_text, 1);
    lv_style_set_border_color(&scr_text_input_dialog_style_text, lv_color_hex(BORDER_COLOR));

    static lv_style_t scr_text_input_dialog_style_text_cursor;
    lv_style_init(&scr_text_input_dialog_style_text_cursor);
    lv_style_set_border_color(&scr_text_input_dialog_style_text_cursor, lv_color_hex(CURSOR_COLOR));

    /* BASE */

    lv_obj_t *scr_text_input_dialog_base = lv_obj_create(lv_scr_act());
    lv_obj_set_width(scr_text_input_dialog_base, lv_obj_get_width(lv_scr_act()));
    lv_obj_set_height(scr_text_input_dialog_base, lv_obj_get_height(lv_scr_act()));
    lv_obj_set_align(scr_text_input_dialog_base, LV_ALIGN_CENTER);
    lv_obj_add_style(scr_text_input_dialog_base, &scr_text_input_dialog_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_text_input_dialog_base, &scr_text_input_dialog_style_base, LV_PART_MAIN);
    lv_obj_remove_flag(scr_text_input_dialog_base, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(scr_text_input_dialog_base, LV_OBJ_FLAG_HIDDEN);

    /* CANCEL BUTTON */

    lv_obj_t *scr_text_input_dialog_button_cancel = lv_button_create(scr_text_input_dialog_base);
    lv_obj_set_width(scr_text_input_dialog_button_cancel, SCR_MAIN_MENU_HEIGHT);
    lv_obj_set_height(scr_text_input_dialog_button_cancel, SCR_MAIN_MENU_HEIGHT - 1); // manual adjustment to match textarea height, which is fixed
    lv_obj_align(scr_text_input_dialog_button_cancel, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_add_style(scr_text_input_dialog_button_cancel, &scr_text_input_dialog_style_main, LV_PART_MAIN);
    lv_obj_set_style_border_width(scr_text_input_dialog_button_cancel, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(scr_text_input_dialog_button_cancel, lv_color_hex(BORDER_COLOR), LV_PART_MAIN);

    lv_obj_t *scr_text_input_dialog_button_cancel_label = lv_label_create(scr_text_input_dialog_button_cancel);
    lv_label_set_text(scr_text_input_dialog_button_cancel_label, LV_SYMBOL_CLOSE);
    lv_obj_center(scr_text_input_dialog_button_cancel_label);

    /* ACCEPT BUTTON */

    lv_obj_t *scr_text_input_dialog_button_accept = lv_button_create(scr_text_input_dialog_base);
    lv_obj_set_width(scr_text_input_dialog_button_accept, SCR_MAIN_MENU_HEIGHT);
    lv_obj_set_height(scr_text_input_dialog_button_accept, SCR_MAIN_MENU_HEIGHT - 1); // manual adjustment to match textarea height, which is fixed
    lv_obj_align(scr_text_input_dialog_button_accept, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_set_style_border_width(scr_text_input_dialog_button_accept, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(scr_text_input_dialog_button_accept, lv_color_hex(BORDER_COLOR), LV_PART_MAIN);
    lv_obj_add_style(scr_text_input_dialog_button_accept, &scr_text_input_dialog_style_main, LV_PART_MAIN);

    lv_obj_t *scr_text_input_dialog_button_accept_label = lv_label_create(scr_text_input_dialog_button_accept);
    lv_label_set_text(scr_text_input_dialog_button_accept_label, LV_SYMBOL_OK);
    lv_obj_center(scr_text_input_dialog_button_accept_label);

    /* KEYBOARD */

    lv_obj_t *scr_text_input_dialog_keyboard = lv_keyboard_create(scr_text_input_dialog_base);
    lv_obj_set_height(scr_text_input_dialog_keyboard, SCR_MAIN_KEYBOARD_HEIGHT);
    lv_obj_set_width(scr_text_input_dialog_keyboard, lv_obj_get_width(lv_scr_act()) - 2 * SCR_MAIN_PADDING);
    lv_obj_align(scr_text_input_dialog_keyboard, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_add_style(scr_text_input_dialog_keyboard, &scr_text_input_dialog_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_text_input_dialog_keyboard, &scr_text_input_dialog_style_keyboard, LV_PART_ITEMS);
    
    /* TEXT AREA */

    lv_obj_t *scr_text_input_dialog_textarea = lv_textarea_create(scr_text_input_dialog_base);
    lv_obj_set_width(scr_text_input_dialog_textarea, lv_obj_get_width(lv_scr_act()) - 2 * SCR_MAIN_MENU_HEIGHT - 4 * SCR_MAIN_PADDING);
    lv_obj_align(scr_text_input_dialog_textarea, LV_ALIGN_TOP_LEFT, SCR_MAIN_MENU_HEIGHT + SCR_MAIN_PADDING, 0);
    lv_obj_add_style(scr_text_input_dialog_textarea, &scr_text_input_dialog_style_main, LV_PART_MAIN);
    lv_obj_add_style(scr_text_input_dialog_textarea, &scr_text_input_dialog_style_text, LV_PART_MAIN);
    lv_obj_add_style(scr_text_input_dialog_textarea, &scr_text_input_dialog_style_text_cursor, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_textarea_set_accepted_chars(scr_text_input_dialog_textarea, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_-."); // only allow alphanumeric characters, slash, underscore, hyphen, and period
    lv_textarea_set_one_line(scr_text_input_dialog_textarea, true);

    lv_keyboard_set_textarea(scr_text_input_dialog_keyboard, scr_text_input_dialog_textarea);

    /* CALLBACK FUNCTIONS */

    lv_obj_add_event_cb(scr_text_input_dialog_button_cancel, scr_text_input_dialog_button_cancel_clicked_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(scr_text_input_dialog_button_accept, scr_text_input_dialog_button_accept_clicked_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(scr_text_input_dialog_keyboard, scr_text_input_dialog_keyboard_value_changed_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(scr_text_input_dialog_textarea, scr_text_input_dialog_textarea_event_cb, LV_EVENT_ALL, NULL);

    /* MISCELLANEOUS */

    return scr_text_input_dialog_base;
}

static void scr_main_menu_value_changed_event_cb(lv_event_t *e)
{
    lv_obj_t *scr_main_menu = (lv_obj_t *)lv_event_get_target_obj(e);
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);
 
    switch (lv_dropdown_get_selected(scr_main_menu)) {
        case 0: // New...
            new_file();
            break;
        case 1: // Open...
            ui_scr_file_explorer_dialog_populate();
            ui_update(true, true, lv_obj_has_flag(scr_main_textarea, LV_OBJ_FLAG_HIDDEN), false, true);
            break;
        case 2: // Save
            save_file();
            break;
        case 3: // Close
            save_file(); // save file before closing
            close_file();
            break;
        default:
            break;
    }
}

static void scr_main_button_rotate_clicked_event_cb(lv_event_t *e)
{
    lv_display_rotation_t rotation = lv_display_get_rotation(ui.display);
    rotation = rotation == LV_DISPLAY_ROTATION_270 ? LV_DISPLAY_ROTATION_0 : rotation + 1; // if rotation is 270, set rotation to 0

    bsp_display_lock(0);

    lv_obj_delete(ui.scr_main); // delete current screens
    lv_obj_delete(ui.scr_file_explorer_dialog);
    lv_obj_delete(ui.scr_text_input_dialog);
    lv_display_set_rotation(ui.display, rotation); // set rotation
    ui.scr_main = get_scr_main(); // init new screens
    ui.scr_file_explorer_dialog = get_scr_file_explorer_dialog();
    ui.scr_text_input_dialog = get_scr_text_input_dialog();

    bsp_display_unlock();
}

static void scr_main_keyboard_value_changed_event_cb(lv_event_t *e)
{
    uint32_t selected_button = 0;
    lv_obj_t *scr_main_keyboard = (lv_obj_t *)lv_event_get_target_obj(e);
    
    selected_button = lv_keyboard_get_selected_button(scr_main_keyboard);

    if (selected_button == 35) { // keyboard icon key
        ui_update(false, true, false, true, true); // hide keyboard
    }
}

static void scr_main_textarea_event_cb(lv_event_t *e)
{
    lv_event_code_t event_code = lv_event_get_code(e);
    lv_obj_t *scr_main_keyboard = lv_obj_get_child(ui.scr_main, 3);

    switch (event_code) {
        case LV_EVENT_CLICKED:
            // fall through
        case LV_EVENT_FOCUSED:
            if (lv_obj_has_flag(scr_main_keyboard, LV_OBJ_FLAG_HIDDEN)) {
                ui_update(false, false, false, true, true); // show keyboard if textarea is touched
            }
            break;
        default:
            break;
    }
}

static void scr_file_explorer_dialog_table_data_value_changed_event_cb(lv_event_t *e)
{
    uint32_t row, col;
    lv_obj_t *scr_file_explorer_dialog_table_data = lv_event_get_target_obj(e);
    lv_obj_t *scr_file_explorer_dialog_base = lv_obj_get_parent(scr_file_explorer_dialog_table_data);
    lv_obj_t *scr_file_explorer_dialog_label_path = lv_obj_get_child(scr_file_explorer_dialog_base, 0);
    lv_obj_t *scr_file_explorer_dialog_button_delete = lv_obj_get_child(scr_file_explorer_dialog_base, 3);
    lv_obj_t *scr_file_explorer_dialog_button_open = lv_obj_get_child(scr_file_explorer_dialog_base, 4);

    lv_table_get_selected_cell(scr_file_explorer_dialog_table_data, &row, &col);

    bsp_display_lock(0);

    if (strcmp(lv_table_get_cell_value(scr_file_explorer_dialog_table_data, row, 0), LV_SYMBOL_FILE) == 0) { // selection is a file
        lv_label_set_text_fmt(scr_file_explorer_dialog_label_path, "%s%s", (const char *)ui.current_directory_path, lv_table_get_cell_value(scr_file_explorer_dialog_table_data, row, 1)); // show path of currently selected file
        if (strcmp((const char *)lv_label_get_text(scr_file_explorer_dialog_label_path), (const char *)ui.current_open_file_path) == 0) { // currently open file, disable open and delete buttons
            lv_obj_add_state(scr_file_explorer_dialog_button_delete, LV_STATE_DISABLED);
            lv_obj_add_state(scr_file_explorer_dialog_button_open, LV_STATE_DISABLED);
        } else {
            lv_obj_clear_state(scr_file_explorer_dialog_button_delete, LV_STATE_DISABLED);
            lv_obj_clear_state(scr_file_explorer_dialog_button_open, LV_STATE_DISABLED);
        }
    } else if (strcmp(lv_table_get_cell_value(scr_file_explorer_dialog_table_data, row, 0), LV_SYMBOL_DIRECTORY) == 0) { // selection is a directory, disable open and delete buttons (todo: directory navigation)
        lv_label_set_text(scr_file_explorer_dialog_label_path, (const char *)ui.current_directory_path);
        lv_obj_add_state(scr_file_explorer_dialog_button_delete, LV_STATE_DISABLED);
        lv_obj_add_state(scr_file_explorer_dialog_button_open, LV_STATE_DISABLED);
    }

    bsp_display_unlock();
}

static void scr_file_explorer_dialog_button_delete_clicked_event_cb(lv_event_t *)
{
    lv_obj_t *scr_file_explorer_dialog_label_path = lv_obj_get_child(ui.scr_file_explorer_dialog, 0);
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);

    bsp_display_lock(0);

    if (remove((const char *)lv_label_get_text(scr_file_explorer_dialog_label_path))) { // attempt to delete selected file
        printf("Failed to delete file: %s\n", lv_label_get_text(scr_file_explorer_dialog_label_path));
    } else {
        ui_scr_file_explorer_dialog_populate(); // repopulate file explorer dialog
        ui_update(true, true, lv_obj_has_flag(scr_main_textarea, LV_OBJ_FLAG_HIDDEN), false, true); // show file explorer dialog
    }

    bsp_display_unlock();
}

static void scr_file_explorer_dialog_button_open_clicked_event_cb(lv_event_t *e)
{
    char *tmp = NULL;
    lv_obj_t *scr_file_explorer_dialog_label_path = lv_obj_get_child(ui.scr_file_explorer_dialog, 0);
    lv_obj_t *scr_main_label_file_path = lv_obj_get_child(ui.scr_main, 1);
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);

    bsp_display_lock(0);

    tmp = get_file_contents(lv_label_get_text(scr_file_explorer_dialog_label_path)); // copy file contents into tmp via separate function 

    if (tmp) {
        memset(ui.current_open_file_path, 0, sizeof(ui.current_open_file_path)); // clear current file path
        strncpy(ui.current_open_file_path, lv_label_get_text(scr_file_explorer_dialog_label_path), strlen(lv_label_get_text(scr_file_explorer_dialog_label_path))); // copy file path label into current file path
        lv_label_set_text(scr_main_label_file_path, (const char *)ui.current_open_file_path); // display file path
        lv_textarea_set_text(scr_main_textarea, tmp); // copy tmp into textarea
        free(tmp); // free resources
        ui_update(false, true, false, true, true); // show text area, hide rotate button
    } else {
        printf("Failed to get file contents: %s\n", lv_label_get_text(scr_file_explorer_dialog_label_path));
    }

    bsp_display_unlock();
}

static void scr_file_explorer_dialog_button_cancel_clicked_event_cb(lv_event_t *e)
{
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);

    ui_update(false, true, lv_obj_has_flag(scr_main_textarea, LV_OBJ_FLAG_HIDDEN), true, true); // return to state from which file explorer dialog was called
}

static void scr_text_input_dialog_button_cancel_clicked_event_cb(lv_event_t *)
{
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);

    ui_update(false, true, lv_obj_has_flag(scr_main_textarea, LV_OBJ_FLAG_HIDDEN), true, true); // return to state from which text input dialog was called
}

static void scr_text_input_dialog_button_accept_clicked_event_cb(lv_event_t *)
{
    char file_path[256] = {0};
    int i;
    FILE *new_file = NULL;
    lv_obj_t *scr_text_input_dialog_textarea = lv_obj_get_child(ui.scr_text_input_dialog, 3);
    lv_obj_t *scr_main_label_file_path = lv_obj_get_child(ui.scr_main, 1);
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);

    sprintf(file_path, "%s", lv_textarea_get_text(scr_text_input_dialog_textarea));

    if (strlen(file_path) <= strlen(ui.current_directory_path)) { // test for empty file name
        printf("File name is empty\n");
        return;
    }

    for (i = strlen(ui.current_directory_path); i < strlen(file_path); i++) { // prohibit '/' characters after fixed text (todo: add support for directory creation)
        if (file_path[i] == '/') {
            printf("Failed to create new file: %s\n", file_path);
            return;
        }
    }

    new_file = fopen(file_path, "w"); // create new file, or overwrite existing file of the same name

    if (new_file == NULL) {
        printf("Failed to create new file: %s\n", file_path);
        return;
    }

    fclose(new_file); // close new file

    bsp_display_lock(0);

    lv_label_set_text(scr_main_label_file_path, file_path); // set file path label to new file path
    lv_textarea_set_text(scr_main_textarea, ""); // clear textarea
    memset(ui.current_open_file_path, 0, sizeof(ui.current_open_file_path)); // clear current open file path
    strncpy(ui.current_open_file_path, file_path, strlen(file_path)); // set current open file path to new file path
    ui_update(false, true, false, true, true); // show new file

    bsp_display_unlock();
}

static void scr_text_input_dialog_keyboard_value_changed_event_cb(lv_event_t *e)
{
    char tmp[256] = {0};
    uint32_t minimum_length = strlen(ui.current_directory_path), selected_button;
    lv_obj_t *scr_text_input_dialog_keyboard = lv_event_get_target(e);
    lv_obj_t *scr_text_input_dialog_textarea = lv_obj_get_child(ui.scr_text_input_dialog, 3);
    lv_obj_t *scr_text_input_dialog_textarea_label = lv_obj_get_child(scr_text_input_dialog_textarea, 0);
    lv_keyboard_mode_t keyboard_mode = lv_keyboard_get_mode(scr_text_input_dialog_keyboard);

    selected_button = lv_keyboard_get_selected_button(scr_text_input_dialog_keyboard);

    bsp_display_lock(0);

    if (lv_textarea_get_cursor_pos(scr_text_input_dialog_textarea) <= minimum_length) {
        lv_textarea_set_cursor_pos(scr_text_input_dialog_textarea, minimum_length);
    }

    if (is_backspace_key(keyboard_mode, selected_button)) { // the only key that needs to be managed is the backspace key
        if (strlen(lv_textarea_get_text(scr_text_input_dialog_textarea)) <= minimum_length) { // if the final character of the fixed text is targeted for deletion...
            lv_textarea_set_text(scr_text_input_dialog_textarea, (const char *)ui.current_directory_path); // ...reinstate the fixed text
        } else if (lv_textarea_get_cursor_pos(scr_text_input_dialog_textarea) <= minimum_length) { // if the operation of the backspace key places the cursor before the end of the fixed text...
            lv_textarea_set_cursor_pos(scr_text_input_dialog_textarea, minimum_length); // ...set the cursor position to the end of the fixed text
            memset(tmp, 0, sizeof(tmp)); // clear tmp
            strncpy(tmp, lv_textarea_get_text(scr_text_input_dialog_textarea) + minimum_length, strlen(lv_textarea_get_text(scr_text_input_dialog_textarea)) - minimum_length);  // copy characters appearing after the fixed text into tmp
            lv_label_set_text_fmt(scr_text_input_dialog_textarea_label, "%s%s", (const char *)ui.current_directory_path, tmp); // update label with fixed text + tmp
            lv_textarea_set_cursor_pos(scr_text_input_dialog_textarea, strlen(lv_textarea_get_text(scr_text_input_dialog_textarea))); // to avoid cursor position artefacts following character deletion, first temporarily place cursor at the end of the text...
            lv_textarea_set_cursor_pos(scr_text_input_dialog_textarea, minimum_length); // ...then place cursor at the start of the text
        }
    }

    bsp_display_unlock();
}

static void scr_text_input_dialog_textarea_event_cb(lv_event_t *e)
{
    uint32_t minimum_length = strlen(ui.current_directory_path);
    lv_event_code_t event_code = lv_event_get_code(e);
    lv_obj_t *scr_text_input_dialog_textarea = lv_event_get_target(e);

    bsp_display_lock(0);

    switch (event_code) {
        case LV_EVENT_CLICKED:
            // fall through
        case LV_EVENT_FOCUSED:
            if (strlen(lv_textarea_get_text(scr_text_input_dialog_textarea)) < minimum_length) { // if textarea text is shorter than the fixed text (should not be possible)...
                lv_textarea_set_text(scr_text_input_dialog_textarea, (const char *)ui.current_directory_path); // ...replace short text with current directory path
            }
            if (lv_textarea_get_cursor_pos(scr_text_input_dialog_textarea) < minimum_length) { // if cursor position is within the fixed text...
                lv_textarea_set_cursor_pos(scr_text_input_dialog_textarea, minimum_length); // ...set cursor position to the end of the fixed text
            }
            break;
        default:
            break;
    }

    bsp_display_unlock();
}

void ui_update(bool scr_main_hidden, bool scr_main_keyboard_hidden, bool scr_main_textarea_hidden, bool scr_file_explorer_dialog_hidden, bool scr_text_input_dialog_hidden)
{
    lv_obj_t *scr_main_label_file_path = lv_obj_get_child(ui.scr_main, 1);
    lv_obj_t *scr_main_button_rotate = lv_obj_get_child(ui.scr_main, 2);
    lv_obj_t *scr_main_keyboard = lv_obj_get_child(ui.scr_main, 3);
    lv_obj_t *scr_main_textarea = lv_obj_get_child(ui.scr_main, 4);

    bsp_display_lock(0);

    if (scr_main_hidden) {
        lv_obj_add_flag(ui.scr_main, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(ui.scr_main, LV_OBJ_FLAG_HIDDEN);
    }

    if (scr_main_keyboard_hidden) { // if keyboard is hidden...
        lv_obj_set_height(scr_main_textarea, lv_obj_get_height(lv_scr_act()) - SCR_MAIN_MENU_HEIGHT - 2 * SCR_MAIN_PADDING); // ...expand textarea to fit
        lv_obj_add_flag(scr_main_keyboard, LV_OBJ_FLAG_HIDDEN);
    } else { // if keyboard is visible...
        lv_obj_set_height(scr_main_textarea, lv_obj_get_height(lv_scr_act()) - SCR_MAIN_MENU_HEIGHT - SCR_MAIN_KEYBOARD_HEIGHT - 3 * SCR_MAIN_PADDING); // ...shrink textarea to fit
        lv_obj_remove_flag(scr_main_keyboard, LV_OBJ_FLAG_HIDDEN);
    }

    if (scr_main_textarea_hidden) { // if textarea is hidden, hide file path label and show rotation button
        lv_obj_add_flag(scr_main_textarea, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(scr_main_label_file_path, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(scr_main_button_rotate, LV_OBJ_FLAG_HIDDEN);
    } else { // if textarea is visible, show file path label and hide rotation button
        lv_obj_remove_flag(scr_main_textarea, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(scr_main_label_file_path, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(scr_main_button_rotate, LV_OBJ_FLAG_HIDDEN);
    }

    if (scr_file_explorer_dialog_hidden) {
        lv_obj_add_flag(ui.scr_file_explorer_dialog, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(ui.scr_file_explorer_dialog, LV_OBJ_FLAG_HIDDEN);
    }

    if (scr_text_input_dialog_hidden) {
        lv_obj_add_flag(ui.scr_text_input_dialog, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(ui.scr_text_input_dialog, LV_OBJ_FLAG_HIDDEN);
    }

    bsp_display_unlock();
}

void ui_scr_file_explorer_dialog_populate()
{
    char current_directory_path_item_path[385], file_size_str[32];
    uint32_t row = 0;
    DIR *current_directory_path_dir; // struct from dirent.h
    struct dirent *current_directory_path_item; // struct from dirent.h
    struct stat current_directory_path_item_stat; // struct from stat.h

    lv_obj_t *scr_file_explorer_dialog_label_path = lv_obj_get_child(ui.scr_file_explorer_dialog, 0);
    lv_obj_t *scr_file_explorer_dialog_table_data = lv_obj_get_child(ui.scr_file_explorer_dialog, 2);
    lv_obj_t *scr_file_explorer_dialog_button_delete = lv_obj_get_child(ui.scr_file_explorer_dialog, 3);
    lv_obj_t *scr_file_explorer_dialog_button_open = lv_obj_get_child(ui.scr_file_explorer_dialog, 4);

    bsp_display_lock(0);

    lv_label_set_text(scr_file_explorer_dialog_label_path, (const char *)ui.current_directory_path);

    lv_table_set_row_cnt(scr_file_explorer_dialog_table_data, 0); // clear table cells

    lv_obj_add_state(scr_file_explorer_dialog_button_delete, LV_STATE_DISABLED); // delete button initial state disabled
    lv_obj_add_state(scr_file_explorer_dialog_button_open, LV_STATE_DISABLED); // open button initial state disabled

    current_directory_path_dir = opendir((const char *)ui.current_directory_path);
    if (current_directory_path_dir) {
        while ((current_directory_path_item = readdir(current_directory_path_dir)) != NULL) { // traverse each file and sub-directory in the directory
            sprintf(current_directory_path_item_path, "%s%s", (const char *)ui.current_directory_path, current_directory_path_item->d_name); // get item full path
            stat(current_directory_path_item_path, &current_directory_path_item_stat); // get stat information
            switch (current_directory_path_item->d_type) { // populate first column with appropriate lv_symbol
                case DT_DIR: // directory
                    lv_table_set_cell_value(scr_file_explorer_dialog_table_data, row, 0, LV_SYMBOL_DIRECTORY);
                    break;
                case DT_REG: // file
                    lv_table_set_cell_value(scr_file_explorer_dialog_table_data, row, 0, LV_SYMBOL_FILE);
                    break;
                default: // other
                    lv_table_set_cell_value(scr_file_explorer_dialog_table_data, row, 0, LV_SYMBOL_WARNING);
                    break;
            }
            lv_table_set_cell_value(scr_file_explorer_dialog_table_data, row, 1, current_directory_path_item->d_name); // populate second column with item path
            sprintf(file_size_str, "%ld", current_directory_path_item_stat.st_size); // copy item size into file_size_str; lv_table_set_cell_value_fmt is the obvious function for directly populating the file size column, but I could not get it to work with st_size, even with a cast
            lv_table_set_cell_value(scr_file_explorer_dialog_table_data, row, 2, file_size_str); // populate third column with contents of file_size_str
            row++;
        }
        closedir(current_directory_path_dir);
    } else {
        printf("Failed to open directory: %s", (const char *)ui.current_directory_path);
    }

    bsp_display_unlock();
}

/* MAIN */

void app_main(void)
{
    mount_sdcard();
    ui_init();
}
