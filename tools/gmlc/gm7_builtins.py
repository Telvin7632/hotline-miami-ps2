"""Вбудовані імена GameMaker 7: змінні інстанса, глобальні змінні, константи.

Джерело — документація GameMaker 7/8 (мова GML). Значення констант, у яких є хоч найменший сумнів,
позначені None: якщо гра їх використовує, резолвер повідомить, і значення треба підтвердити
(R1.4, звірка з OpenGMK / документацією GM7). Рушій GameMaker — не дані гри, тому правило
Zero Guessing тут означає «лише документована семантика», а не «лише з exe».
"""

# Змінні інстанса (читаються/пишуться як змінні поточного інстанса).
INSTANCE_VARS = {
    "x", "y", "xprevious", "yprevious", "xstart", "ystart",
    "hspeed", "vspeed", "direction", "speed", "friction", "gravity", "gravity_direction",
    "path_index", "path_position", "path_positionprevious", "path_speed", "path_scale",
    "path_orientation", "path_endaction",
    "object_index", "id", "solid", "persistent", "mask_index", "alarm",
    "timeline_index", "timeline_position", "timeline_speed",
    "visible", "sprite_index", "sprite_width", "sprite_height", "sprite_xoffset", "sprite_yoffset",
    "image_number", "image_index", "image_speed", "depth",
    "image_xscale", "image_yscale", "image_angle", "image_alpha", "image_blend",
    "bbox_left", "bbox_right", "bbox_top", "bbox_bottom",
}

# Глобальні вбудовані змінні (без префікса global.).
GLOBAL_VARS = {
    "room", "room_first", "room_last", "room_width", "room_height", "room_caption",
    "room_speed", "room_persistent", "transition_kind", "transition_steps",
    "background_color", "background_showcolor", "background_visible", "background_foreground",
    "background_index", "background_x", "background_y", "background_width", "background_height",
    "background_htiled", "background_vtiled", "background_xscale", "background_yscale",
    "background_hspeed", "background_vspeed", "background_blend", "background_alpha",
    "view_enabled", "view_current", "view_visible", "view_xview", "view_yview", "view_wview",
    "view_hview", "view_xport", "view_yport", "view_wport", "view_hport", "view_angle",
    "view_hborder", "view_vborder", "view_hspeed", "view_vspeed", "view_object",
    "score", "lives", "health", "show_score", "show_lives", "show_health",
    "caption_score", "caption_lives", "caption_health",
    "fps", "current_time", "current_year", "current_month", "current_day", "current_weekday",
    "current_hour", "current_minute", "current_second",
    "mouse_x", "mouse_y", "mouse_button", "mouse_lastbutton",
    "keyboard_key", "keyboard_lastkey", "keyboard_lastchar", "keyboard_string",
    "cursor_sprite", "instance_count", "instance_id",
    "secure_mode", "error_occurred", "error_last", "debug_mode",
    "gamemaker_registered", "gamemaker_pro", "gamemaker_version",
    "working_directory", "program_directory", "temp_directory",
    "event_type", "event_number", "event_object", "event_action",
    "argument", "argument_count", "argument_relative",
} | {f"argument{i}" for i in range(16)}

C = {  # кольори (BGR, як у GM)
    "c_aqua": 16776960, "c_black": 0, "c_blue": 16711680, "c_dkgray": 4210752,
    "c_fuchsia": 16711935, "c_gray": 8421504, "c_green": 32768, "c_lime": 65280,
    "c_ltgray": 12632256, "c_maroon": 128, "c_navy": 8388608, "c_olive": 32896,
    "c_purple": 8388736, "c_red": 255, "c_silver": 12632256, "c_teal": 8421376,
    "c_white": 16777215, "c_yellow": 65535, "c_orange": 4235519,
}
CONSTANTS = {
    "true": 1, "false": 0, "pi": 3.141592653589793,
    "self": -1, "other": -2, "all": -3, "noone": -4, "global": -5,
    **C,
    "bm_normal": 0, "bm_add": 1, "bm_max": 2, "bm_subtract": 3,
    "bm_zero": 1, "bm_one": 2, "bm_src_color": 3, "bm_inv_src_color": 4, "bm_src_alpha": 5,
    "bm_inv_src_alpha": 6, "bm_dest_alpha": 7, "bm_inv_dest_alpha": 8, "bm_dest_color": 9,
    "bm_inv_dest_color": 10, "bm_src_alpha_sat": 11,
    "fa_left": 0, "fa_center": 1, "fa_right": 2, "fa_top": 0, "fa_middle": 1, "fa_bottom": 2,
    "mb_any": -1, "mb_none": 0, "mb_left": 1, "mb_right": 2, "mb_middle": 3,
    "ev_create": 0, "ev_destroy": 1, "ev_alarm": 2, "ev_step": 3, "ev_collision": 4,
    "ev_keyboard": 5, "ev_mouse": 6, "ev_other": 7, "ev_draw": 8, "ev_keypress": 9,
    "ev_keyrelease": 10, "ev_step_normal": 0, "ev_step_begin": 1, "ev_step_end": 2,
    "ev_outside": 0, "ev_boundary": 1, "ev_game_start": 2, "ev_game_end": 3,
    "ev_room_start": 4, "ev_room_end": 5, "ev_no_more_lives": 6, "ev_animation_end": 7,
    "ev_end_of_path": 8, "ev_no_more_health": 9,
    **{f"ev_user{i}": 10 + i for i in range(16)},
    # номери подій миші (збігаються з номерами подій, які бачить декомпілятор: 50/51/53/54)
    "ev_left_button": 0, "ev_right_button": 1, "ev_middle_button": 2, "ev_no_button": 3,
    "ev_left_press": 4, "ev_right_press": 5, "ev_middle_press": 6,
    "ev_left_release": 7, "ev_right_release": 8, "ev_middle_release": 9,
    "ev_mouse_enter": 10, "ev_mouse_leave": 11,
    "ev_global_left_button": 50, "ev_global_right_button": 51, "ev_global_middle_button": 52,
    "ev_global_left_press": 53, "ev_global_right_press": 54, "ev_global_middle_press": 55,
    "ev_global_left_release": 56, "ev_global_right_release": 57, "ev_global_middle_release": 58,
    "pr_pointlist": 1, "pr_linelist": 2, "pr_linestrip": 3, "pr_trianglelist": 4,
    "pr_trianglestrip": 5, "pr_trianglefan": 6,
    "dll_cdecl": 0, "dll_stdcall": 1, "ty_real": 0, "ty_string": 1,
    "vk_nokey": 0, "vk_anykey": 1, "vk_backspace": 8, "vk_tab": 9, "vk_enter": 13,
    "vk_return": 13, "vk_shift": 16, "vk_control": 17, "vk_alt": 18, "vk_pause": 19,
    "vk_escape": 27, "vk_space": 32, "vk_pageup": 33, "vk_pagedown": 34, "vk_end": 35,
    "vk_home": 36, "vk_left": 37, "vk_up": 38, "vk_right": 39, "vk_down": 40,
    "vk_printscreen": 44, "vk_insert": 45, "vk_delete": 46,
    **{f"vk_numpad{i}": 96 + i for i in range(10)},
    "vk_multiply": 106, "vk_add": 107, "vk_subtract": 109, "vk_decimal": 110, "vk_divide": 111,
    **{f"vk_f{i}": 111 + i for i in range(1, 13)},
    "vk_lshift": 160, "vk_rshift": 161, "vk_lcontrol": 162, "vk_rcontrol": 163,
    "vk_lalt": 164, "vk_ralt": 165,
}
