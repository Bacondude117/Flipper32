#include "../archive_i.h"
#include "../helpers/archive_browser.h"
#include <storage/storage.h>

#define TAG "Archive"

#include "../helpers/archive_text.h"
#include <sdkconfig.h>

/* Bytes read into the viewer. Bigger files show their last part. Every wrapped
 * line becomes its own string, so keep this small on boards without PSRAM. */
#if CONFIG_SPIRAM
#define SHOW_MAX_FILE_SIZE (16 * 1024)
#else
#define SHOW_MAX_FILE_SIZE (4 * 1024)
#endif

void archive_scene_show_widget_callback(GuiButtonType result, InputType type, void* context) {
    furi_assert(context);
    ArchiveApp* app = (ArchiveApp*)context;
    if(type == InputTypeShort) {
        view_dispatcher_send_custom_event(app->view_dispatcher, result);
    }
}

static void archive_show_error(ArchiveApp* instance, const char* text) {
    widget_add_text_box_element(
        instance->widget, 0, 0, 128, 64, AlignLeft, AlignCenter, text, false);
}

/* Reads the file (or its last SHOW_MAX_FILE_SIZE bytes) into `out`. */
static const char* archive_show_read(Storage* fs_api, const char* path, FuriString* out) {
    FileInfo fileinfo;
    if(storage_common_stat(fs_api, path, &fileinfo) != FSE_OK) {
        return "\e#Error:\nFile system error\e#";
    }
    if(fileinfo.size == 0) {
        return "\e#Error:\nFile is empty\e#";
    }

    size_t offset = archive_text_read_offset(fileinfo.size, SHOW_MAX_FILE_SIZE);
    size_t want = fileinfo.size - offset;
    uint8_t* buf = malloc(want);
    const char* err = NULL;
    File* file = storage_file_alloc(fs_api);

    do {
        if(!storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING) ||
           (offset && !storage_file_seek(file, offset, true))) {
            err = "\e#Error:\nStorage file open error\e#";
            break;
        }
        size_t got = storage_file_read(file, buf, want);
        if(storage_file_get_error(file) != FSE_OK) {
            err = "\e#Error:\nStorage file open error\e#";
            break;
        }
        got = archive_text_clean(buf, got, offset > 0);
        if(got == 0) {
            err = "\e#Error:\nFile is empty\e#";
            break;
        }
        if(offset) {
            furi_string_printf(out, "\e*[last %d KB shown]\n", SHOW_MAX_FILE_SIZE / 1024);
        }
        furi_string_cat_printf(out, "%.*s", (int)got, (const char*)buf);
    } while(false);

    storage_file_close(file);
    storage_file_free(file);
    free(buf);
    return err;
}

void archive_scene_show_on_enter(void* context) {
    furi_assert(context);
    ArchiveApp* instance = context;

    FuriString* filename = furi_string_alloc();
    FuriString* buffer = furi_string_alloc();

    ArchiveFile_t* current = archive_get_current_file(instance->browser);
    Storage* fs_api = furi_record_open(RECORD_STORAGE);

    const char* err = archive_show_read(fs_api, furi_string_get_cstr(current->path), buffer);
    if(err) {
        archive_show_error(instance, err);
    } else {
        widget_add_text_scroll_element(
            instance->widget, 0, 0, 128, 64, furi_string_get_cstr(buffer));
    }

    // This one to return and cursor select this file
    path_extract_filename_no_ext(furi_string_get_cstr(current->path), filename);
    strlcpy(instance->text_store, furi_string_get_cstr(filename), MAX_NAME_LEN);

    furi_string_free(buffer);
    furi_record_close(RECORD_STORAGE);
    furi_string_free(filename);

    view_dispatcher_switch_to_view(instance->view_dispatcher, ArchiveViewWidget);
}

bool archive_scene_show_on_event(void* context, SceneManagerEvent event) {
    furi_assert(context);
    ArchiveApp* app = (ArchiveApp*)context;

    if(event.type == SceneManagerEventTypeCustom) {
        scene_manager_next_scene(app->scene_manager, ArchiveAppSceneBrowser);
        return true;
    }
    return false;
}

void archive_scene_show_on_exit(void* context) {
    furi_assert(context);
    ArchiveApp* app = (ArchiveApp*)context;

    widget_reset(app->widget);
}
