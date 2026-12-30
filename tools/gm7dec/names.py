"""Назви подій GameMaker 7."""

EVENT_TYPES = [
    "Create", "Destroy", "Alarm", "Step", "Collision", "Keyboard",
    "Mouse", "Other", "Draw", "KeyPress", "KeyRelease",
]

STEP_NAMES = {0: "Step", 1: "BeginStep", 2: "EndStep"}

OTHER_NAMES = {
    0: "OutsideRoom", 1: "IntersectBoundary", 2: "GameStart", 3: "GameEnd",
    4: "RoomStart", 5: "RoomEnd", 6: "NoMoreLives", 7: "AnimationEnd",
    8: "EndOfPath", 9: "NoMoreHealth",
}
for _i in range(16):
    OTHER_NAMES[10 + _i] = f"User{_i}"

MOUSE_NAMES = {
    0: "LeftButton", 1: "RightButton", 2: "MiddleButton", 3: "NoButton",
    4: "LeftPressed", 5: "RightPressed", 6: "MiddlePressed",
    7: "LeftReleased", 8: "RightReleased", 9: "MiddleReleased",
    10: "MouseEnter", 11: "MouseLeave",
    50: "GlobalLeftButton", 51: "GlobalRightButton", 52: "GlobalMiddleButton",
    53: "GlobalLeftPressed", 54: "GlobalRightPressed", 55: "GlobalMiddlePressed",
    56: "GlobalLeftReleased", 57: "GlobalRightReleased", 58: "GlobalMiddleReleased",
    60: "WheelUp", 61: "WheelDown",
}

VK_NAMES = {
    0: "vk_nokey", 1: "vk_anykey", 8: "vk_backspace", 9: "vk_tab", 13: "vk_enter",
    16: "vk_shift", 17: "vk_control", 18: "vk_alt", 19: "vk_pause", 27: "vk_escape",
    32: "vk_space", 33: "vk_pageup", 34: "vk_pagedown", 35: "vk_end", 36: "vk_home",
    37: "vk_left", 38: "vk_up", 39: "vk_right", 40: "vk_down", 45: "vk_insert",
    46: "vk_delete",
}
for _c in range(48, 58):
    VK_NAMES[_c] = f"'{chr(_c)}'"
for _c in range(65, 91):
    VK_NAMES[_c] = f"'{chr(_c)}'"
for _i in range(1, 13):
    VK_NAMES[111 + _i] = f"vk_f{_i}"


def event_name(etype: int, num: int, object_names=None) -> str:
    base = EVENT_TYPES[etype]
    if base == "Alarm":
        return f"Alarm[{num}]"
    if base == "Step":
        return STEP_NAMES.get(num, f"Step[{num}]")
    if base == "Collision":
        nm = object_names[num] if object_names and 0 <= num < len(object_names) else None
        return f"Collision:{nm}({num})" if nm else f"Collision:#{num}"
    if base == "Other":
        return OTHER_NAMES.get(num, f"Other[{num}]")
    if base == "Mouse":
        return f"Mouse:{MOUSE_NAMES.get(num, num)}"
    if base in ("Keyboard", "KeyPress", "KeyRelease"):
        return f"{base}:{VK_NAMES.get(num, num)}"
    if base == "Draw":
        return "Draw" if num == 0 else f"Draw[{num}]"
    return base if num == 0 else f"{base}[{num}]"
