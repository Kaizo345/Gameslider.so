// Separate User / CPU gameplay sliders for NBA 2K20 (arm64-v8a).
// Slider set 0 = User team, slider set 1 = CPU team.
#define _GNU_SOURCE
#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wchar.h>

// Messages go to Logcat and to Download/usercpu_log.txt
static void LOG(const char *fmt, ...) {
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    __android_log_print(ANDROID_LOG_INFO, "UserCpuSliders", "%s", msg);

    FILE *f = fopen("/sdcard/Download/usercpu_log.txt", "a");
    if (!f) return;
    fprintf(f, "%s\n", msg);
    fclose(f);
}
#define SYM_INDEX "_Z21AI_GetPlayerTuneIndexPK7AI_TEAM"
#define SYM_HUMAN "_Z34Cch_DetermineIsTeamHumanControlledP7AI_TEAM5_bool"

typedef bool (*is_human_fn)(const void *team, bool check_lock);
static is_human_fn is_human;

#define SYM_SUB_CRC "_Z16Menu_SetPageTextP16PROCESS_INSTANCE10string_crc"
#define SYM_SUB_CB "_Z21Menu_SetMenuTitleTextP16PROCESS_INSTANCEPFvP8GAMETEXTlEl"
#define SYM_DRAW "_ZN8GAMETEXT72DrawVar_DONT_EVEN_THINK_ABOUT_CALLING_THIS_OR_I_WILL_CHOP_YOUR_HANDS_OFFEPKwP8VCVALIST"

// Page labels: the slider menu passes one of two text ids, one per set.
typedef struct { int32_t pos, count; void *args; void *extra; } text_args;
static void (*draw_text)(void *gametext, const wchar_t *text, text_args *args);
static void (*set_title_cb)(void *proc, void (*cb)(void *, long), long data);
static void (*set_sub_crc)(void *proc, uint32_t crc);

static void draw_label(void *gametext, long set) {
    text_args none = {0, 0, 0, 0};
    draw_text(gametext, set == 0 ? L"User Sliders" : L"CPU Sliders", &none);
}

// The slider screen reports which set is showing: rename the top title to match.
static void sub_page_text(void *proc, uint32_t crc) {
    set_sub_crc(proc, crc);
    if (crc == 0xB8434C55u) { LOG("showing set 0 (User)"); set_title_cb(proc, draw_label, 0); }
    else if (crc == 0x2B6316FDu) { LOG("showing set 1 (CPU)"); set_title_cb(proc, draw_label, 1); }
}

static int tune_index(const void *team) {
    if (!team) return 1;
    return is_human(team, false) ? 0 : 1;
}

// Repoint the game's GOT slots for one function.
struct hook { const char *name; void *fn; int count; };
static int patch(struct dl_phdr_info *info, size_t size, void *out) {
    (void)size;
    struct hook *h = out;
    if (!info->dlpi_name || !strstr(info->dlpi_name, "libnba")) return 0;
    const ElfW(Dyn) *dyn = 0;
    for (int i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC)
            dyn = (const void *)(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
    if (!dyn) return 0;

    const ElfW(Sym) *sym = 0; const char *str = 0;
    const ElfW(Rela) *rel = 0; size_t relsz = 0;
    for (; dyn->d_tag != DT_NULL; dyn++) {
        uintptr_t p = dyn->d_un.d_ptr;
        if (p < info->dlpi_addr) p += info->dlpi_addr;
        if (dyn->d_tag == DT_SYMTAB) sym = (const void *)p;
        else if (dyn->d_tag == DT_STRTAB) str = (const void *)p;
        else if (dyn->d_tag == DT_JMPREL) rel = (const void *)p;
        else if (dyn->d_tag == DT_PLTRELSZ) relsz = dyn->d_un.d_val;
    }
    if (!sym || !str || !rel) return 0;

    long page = sysconf(_SC_PAGESIZE);
    for (size_t i = 0; i < relsz / sizeof(*rel); i++) {
        if (strcmp(str + sym[ELF64_R_SYM(rel[i].r_info)].st_name, h->name)) continue;
        void **slot = (void **)(info->dlpi_addr + rel[i].r_offset);
        void *start = (void *)((uintptr_t)slot & ~((uintptr_t)page - 1));
        if (mprotect(start, page, PROT_READ | PROT_WRITE)) return 0;
        *slot = h->fn;
        h->count++;
    }
    return 0;
}

// Add the game's own "Game Sliders" entry to the end of 2KNav Options.
// Menu layout: item list pointer at +0x58, item count at +0xB0.
#define MENU_ITEMS 0x58
#define MENU_COUNT 0xB0
#define ITEM_SIZE 0xEA8
#define ITEM_TARGET 0x28

static int add_game_sliders(void *game) {
    uint8_t *options = dlsym(game, "SlideOnNav_OptionsMenu");
    uint8_t *mynba = dlsym(game, "SlideOnNav_MyNBAMenu");
    void *sliders = dlsym(game, "GameSliderMenu_Main");
    if (!options || !mynba || !sliders) return 0;

    uint8_t *items = *(uint8_t **)(options + MENU_ITEMS);
    int32_t count = *(int32_t *)(options + MENU_COUNT);
    uint8_t *source = *(uint8_t **)(mynba + MENU_ITEMS);
    int32_t source_count = *(int32_t *)(mynba + MENU_COUNT);
    if (!items || !source || count < 1 || count > 16 || source_count < 1 || source_count > 16)
        return 0;

    for (int i = 0; i < count; i++)
        if (*(void **)(items + i * ITEM_SIZE + ITEM_TARGET) == sliders) return 1;

    for (int i = 0; i < source_count; i++) {
        uint8_t *item = source + i * ITEM_SIZE;
        if (*(void **)(item + ITEM_TARGET) != sliders) continue;
        uint8_t *list = malloc((size_t)(count + 1) * ITEM_SIZE);
        if (!list) return 0;
        memcpy(list, items, (size_t)count * ITEM_SIZE);
        memcpy(list + count * ITEM_SIZE, item, ITEM_SIZE);
        *(uint8_t **)(options + MENU_ITEMS) = list;
        *(int32_t *)(options + MENU_COUNT) = count + 1;
        return 1;
    }
    return 0;
}

// Turn the Credits button (main menu > Options) into Game Sliders.
// Each menu item holds up to 64 sub-buttons from +0x30, 0x38 bytes apart:
// text id at +0, target menu at +8.
#define SUB_FIRST 0x30
#define SUB_SIZE 0x38
#define SUB_COUNT 64
#define TEXT_GAME_SLIDERS 0xEF6FC69Au

static int credits_to_sliders(void *game) {
    uint8_t *menu = dlsym(game, "SlideOnNav_MainMenu");
    void *credits = dlsym(game, "CreditsMenu");
    void *sliders = dlsym(game, "GameSliderMenu_Main");
    if (!menu || !credits || !sliders) return 0;

    uint8_t *items = *(uint8_t **)(menu + MENU_ITEMS);
    int32_t count = *(int32_t *)(menu + MENU_COUNT);
    if (!items || count < 1 || count > 16) return 0;

    int changed = 0;
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < SUB_COUNT; j++) {
            uint8_t *sub = items + i * ITEM_SIZE + SUB_FIRST + j * SUB_SIZE;
            if (*(void **)(sub + 8) != credits) continue;
            *(uint32_t *)sub = TEXT_GAME_SLIDERS;
            *(void **)(sub + 8) = sliders;
            changed++;
        }
    }
    return changed;
}

// Next / Previous walk through all User pages, then all CPU pages.
// Offsets are for this exact libnba2k20_clean_opt.so build.
#define OFF_MENU 0x29925c8      /* GameSliderMenu_Main */
#define OFF_PAGE 0x2993908      /* int page, int page count */
#define OFF_NEXT 0x19473f0
#define OFF_PREV 0x194743c
#define OFF_TOGGLE 0x1947364
#define OFF_NEXT_SLOT 0x257f708
#define OFF_PREV_SLOT 0x257f738

typedef void (*button_fn)(void *proc);
static button_fn game_next, game_prev, game_toggle;
static int (*get_set)(void);
static const int32_t *page;

static void turn_page(void *proc, button_fn move, int edge) {
    int set = get_set();
    int want = page[0] == edge ? !set : set;
    move(proc);                 /* the game resets to set 0 here */
    if (get_set() != want) game_toggle(proc);
}
static void next_page(void *proc) { turn_page(proc, game_next, page[1] - 1); }
static void prev_page(void *proc) { turn_page(proc, game_prev, 0); }

static int swap_pointer(uintptr_t at, button_fn expected, button_fn replacement) {
    void **slot = (void **)at;
    if (*slot != (void *)expected) return 0;   /* different build: leave it */
    long size = sysconf(_SC_PAGESIZE);
    if (mprotect((void *)(at & ~((uintptr_t)size - 1)), size, PROT_READ | PROT_WRITE)) return 0;
    *slot = (void *)replacement;
    return 1;
}

static int hook_next_button(void *game) {
    uint8_t *menu = dlsym(game, "GameSliderMenu_Main");
    get_set = dlsym(game, "_Z17TuneData_GetIndexv");
    if (!menu || !get_set) return 0;
    uintptr_t base = (uintptr_t)menu - OFF_MENU;
    page = (const int32_t *)(base + OFF_PAGE);
    game_next = (button_fn)(base + OFF_NEXT);
    game_prev = (button_fn)(base + OFF_PREV);
    game_toggle = (button_fn)(base + OFF_TOGGLE);
    return swap_pointer(base + OFF_NEXT_SLOT, game_next, next_page) +
           swap_pointer(base + OFF_PREV_SLOT, game_prev, prev_page);
}

__attribute__((constructor)) static void init(void) {
    LOG("mod started, version 9");
    void *game = dlopen("libnba2k20_clean_opt.so", RTLD_NOW);
    if (!game) game = dlopen("libnba_clean_opt.so", RTLD_NOW);
    if (!game) { LOG("could not load the game library"); return; }
    is_human = (is_human_fn)dlsym(game, SYM_HUMAN);
    if (!is_human) { LOG("team check not found"); return; }
    LOG("Game Sliders in Options: %s", add_game_sliders(game) ? "added" : "FAILED");

    LOG("Credits button changed: %d", credits_to_sliders(game));

    LOG("Next/Previous buttons hooked: %d", hook_next_button(game));

    struct hook idx = {SYM_INDEX, (void *)tune_index, 0};
    dl_iterate_phdr(patch, &idx);
    LOG("team hook: %d slot(s)", idx.count);

    draw_text = dlsym(game, SYM_DRAW);
    set_title_cb = dlsym(game, SYM_SUB_CB);
    set_sub_crc = dlsym(game, SYM_SUB_CRC);
    if (draw_text && set_title_cb && set_sub_crc) {
        struct hook lbl = {SYM_SUB_CRC, (void *)sub_page_text, 0};
        dl_iterate_phdr(patch, &lbl);
        LOG("label hook: %d slot(s)", lbl.count);
    }
}
