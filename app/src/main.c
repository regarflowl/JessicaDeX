#include "common.h"

#include <stdbool.h>
#include <stdio.h>
#ifdef HAVE_V4L2
# include <libavdevice/avdevice.h>
#endif
#include <SDL3/SDL.h>

#include "cli.h"
#include "dex_ui/dex_ui.h"
#include "events.h"
#include "options.h"
#include "scrcpy.h"
#ifdef HAVE_USB
# include "usb/scrcpy_otg.h"
#endif
#include "util/log.h"
#include "util/net.h"
#include "util/term.h"
#include "version.h"

#ifdef _WIN32
#include <windows.h>
#include "util/str.h"
#endif

static int
main_scrcpy(int argc, char *argv[]) {
#ifdef _WIN32
    // disable buffering, we want logs immediately
    // even line buffering (setvbuf() with mode _IOLBF) is not sufficient
    setbuf(stdout, NULL);
    setbuf(stderr, NULL);
#endif

    printf("scrcpy " SCRCPY_VERSION
           " <https://github.com/Genymobile/scrcpy>\n");

    // Configure logs before parsing the arguments, which may log messages
    sc_log_configure();

    struct scrcpy_cli_args args = {
        .opts = scrcpy_options_default,
        .help = false,
        .version = false,
        .pause_on_exit = SC_PAUSE_ON_EXIT_UNDEFINED,
    };

#ifndef NDEBUG
    args.opts.log_level = SC_LOG_LEVEL_DEBUG;
#endif

    enum scrcpy_exit_code ret;

    bool term_title_saved = false;
    bool launch_gui = false;
    char log_path[1024] = {0};
    bool log_file_opened = false;

    if (!scrcpy_init_from_argv(&args, argc, argv)) {
        ret = SCRCPY_EXIT_FAILURE;
        goto end;
    }

    if (args.opts.update_terminal_title) {
        sc_term_save_title();
        sc_term_set_title("scrcpy");
        term_title_saved = true;
    }

    if (args.help) {
        scrcpy_print_usage(argv[0]);
        ret = SCRCPY_EXIT_SUCCESS;
        goto end;
    }

    if (args.version) {
        scrcpy_print_version();
        ret = SCRCPY_EXIT_SUCCESS;
        goto end;
    }

#ifdef _WIN32
    launch_gui = args.opts.gui_mode || argc == 1;
#else
    launch_gui = args.opts.gui_mode;
#endif

    // Preserve validated CLI defaults (e.g. resolved audio_source/render_fit) across launcher loops
    const struct scrcpy_options base_opts = args.opts;

    for (;;) {
        if (launch_gui) {
            args.opts = base_opts;
            if (!sc_ui_run_launcher(&args.opts)) {
                ret = SCRCPY_EXIT_SUCCESS;
                goto end;
            }
            if (sc_ui_get_log_path(log_path, sizeof(log_path))) {
                log_file_opened = sc_log_set_file(log_path);
            }
        }

#ifdef HAVE_V4L2
        if (args.opts.v4l2_device) {
            avdevice_register_all();
        }
#endif

        if (!net_init()) {
            ret = SCRCPY_EXIT_FAILURE;
            goto end;
        }

        if (!sc_main_thread_init()) {
            ret = SCRCPY_EXIT_FAILURE;
            net_cleanup();
            goto end;
        }

#ifdef HAVE_USB
        ret = args.opts.otg ? scrcpy_otg(&args.opts) : scrcpy(&args.opts);
#else
        ret = scrcpy(&args.opts);
#endif

        sc_main_thread_destroy();
        net_cleanup();

        if (launch_gui && sc_ui_consume_return_to_launcher()) {
            sc_log_close_file();
            log_file_opened = false;
            continue;
        }
        break;
    }

end:
    if (launch_gui && ret == SCRCPY_EXIT_FAILURE) {
        char last_err[512] = {0};
        sc_log_copy_last_error(last_err, sizeof(last_err));
        char msg[1792];
        if (last_err[0] && log_file_opened) {
            snprintf(msg, sizeof(msg),
                     "Session failed to start.\n\n"
                     "Error: %s\n\n"
                     "Log file: %s\n\n"
                     "Check that:\n"
                     "- Phone is connected and USB Debugging is authorized\n"
                     "- Root access (su) is granted for Samsung DeX mode\n"
                     "- No other JessicaDeX session is running",
                     last_err, log_path);
        } else if (last_err[0]) {
            snprintf(msg, sizeof(msg),
                     "Session failed to start.\n\n"
                     "Error: %s\n\n"
                     "Check that:\n"
                     "- Phone is connected and USB Debugging is authorized\n"
                     "- Root access (su) is granted for Samsung DeX mode\n"
                     "- No other JessicaDeX session is running",
                     last_err);
        } else if (log_file_opened) {
            snprintf(msg, sizeof(msg),
                     "Session failed to start.\n\n"
                     "Log file: %s\n\n"
                     "Check that:\n"
                     "- Phone is connected and USB Debugging is authorized\n"
                     "- Root access (su) is granted for Samsung DeX mode\n"
                     "- No other JessicaDeX session is running",
                     log_path);
        } else {
            snprintf(msg, sizeof(msg),
                     "Session failed to start.\n\n"
                     "Check that:\n"
                     "- Phone is connected and USB Debugging is authorized\n"
                     "- Root access (su) is granted for Samsung DeX mode\n"
                     "- No other JessicaDeX session is running");
        }
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "JessicaDeX", msg, NULL);
    }

    sc_log_close_file();

    if (args.pause_on_exit == SC_PAUSE_ON_EXIT_TRUE ||
            (args.pause_on_exit == SC_PAUSE_ON_EXIT_IF_ERROR &&
                ret != SCRCPY_EXIT_SUCCESS)) {
        printf("Press Enter to continue...\n");
        getchar();
    }

    if (term_title_saved) {
        sc_term_set_title(""); // fallback if restore is ignored
        sc_term_restore_title();
    }

    return ret;
}

int
main(int argc, char *argv[]) {
#ifndef _WIN32
    return main_scrcpy(argc, argv);
#else
    (void) argc;
    (void) argv;
    int wargc;
    wchar_t **wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (!wargv) {
        LOG_OOM();
        return SCRCPY_EXIT_FAILURE;
    }

    char **argv_utf8 = malloc((wargc + 1) * sizeof(*argv_utf8));
    if (!argv_utf8) {
        LOG_OOM();
        LocalFree(wargv);
        return SCRCPY_EXIT_FAILURE;
    }

    argv_utf8[wargc] = NULL;

    for (int i = 0; i < wargc; ++i) {
        argv_utf8[i] = sc_str_from_wchars(wargv[i]);
        if (!argv_utf8[i]) {
            LOG_OOM();
            for (int j = 0; j < i; ++j) {
                free(argv_utf8[j]);
            }
            LocalFree(wargv);
            free(argv_utf8);
            return SCRCPY_EXIT_FAILURE;
        }
    }

    LocalFree(wargv);

    int ret = main_scrcpy(wargc, argv_utf8);

    for (int i = 0; i < wargc; ++i) {
        free(argv_utf8[i]);
    }
    free(argv_utf8);

    return ret;
#endif
}
