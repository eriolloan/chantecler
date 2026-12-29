# The interface's modules

<!-- Written whole by tools/ipod6g/docsync.py, from the device build's
     objects and the sources. Never edited by hand, and a conflict in it
     is never resolved by hand: run docsync.py again. -->

What each file under `apps/shell/` is, who uses whom, and where the
functions the documents name are today. `check.sh` rewrites this file;
[ARCHITECTURE.md](ARCHITECTURE.md#5-map-of-the-modules) says how to
read it.

## Modules

A role is the first sentence of the module's header. Exports are what
other files link against, code + data; a module is used by, and uses,
so many others.

| Module | Role | Lines | Exports (code + data) | Used by | Uses | In a cycle |
|---|---|---|---|---|---|---|
| `shell.c` | The kernel, and what the interface's files share | 2024 | 46 + 25 | 25 | 22 | yes |
| `widgets.c` | The interface's drawing kit, shared by its screens | 1458 | 57 + 21 | 19 | 0 | no |
| `loaders.c` | Where a column's rows come from, and the walks the panels share | 1066 | 34 + 6 | 14 | 6 | yes |
| `scene.c` | The scene graph and the frame | 1295 | 8 + 6 | 14 | 14 | yes |
| `art.c` | The covers and the thread that loads them | 2198 | 20 + 32 | 13 | 9 | yes |
| `npdraw.c` | Now Playing, Up next over it, and the quick screen | 516 | 15 + 0 | 13 | 11 | yes |
| `input.c` | What a button does | 2008 | 12 + 0 | 11 | 28 | yes |
| `stats.c` | The interface's measurement | 714 | 21 + 22 | 11 | 4 | yes |
| `chrome.c` | The status bar, the title and header, the database's bar in it, and the toasts | 268 | 18 + 0 | 10 | 7 | yes |
| `playlists.c` | The playlists: the catalog, a playlist's tracks, and making them | 1578 | 44 + 5 | 9 | 8 | yes |
| `rows.c` | Rows and the column that stacks them | 909 | 8 + 2 | 9 | 15 | yes |
| `home.c` | The home screen: its menu and the panel beside it | 590 | 8 + 8 | 8 | 15 | yes |
| `layout.c` | The scene's geometry: what each level shows and where it sits | 435 | 21 + 2 | 7 | 6 | yes |
| `queue.c` | Up next, over Now Playing | 305 | 5 + 13 | 7 | 9 | yes |
| `addtracks.c` | Add Tracks' store: the tracks checked for a playlist | 183 | 11 + 1 | 6 | 3 | yes |
| `launch.c` | A press that plays | 426 | 16 + 11 | 6 | 10 | yes |
| `drive.c` | The drive's power, as the interface asks for it | 124 | 4 + 0 | 5 | 2 | yes |
| `prefs.c` | The settings panels | 426 | 9 + 8 | 5 | 3 | yes |
| `eq.c` | The Equalizer | 480 | 3 + 1 | 4 | 5 | yes |
| `marks.c` | Played marks: what the user said of an episode or a book's file this session, ahead of the database | 129 | 5 + 0 | 4 | 0 | no |
| `genres.c` | Genres, which the tags spell many ways | 183 | 2 + 0 | 3 | 1 | yes |
| `keyboard.c` | The keyboard | 602 | 2 + 1 | 3 | 4 | yes |
| `shows.c` | The shows' and books' state | 318 | 9 + 0 | 3 | 8 | yes |
| `views.c` | The table of the views, the screens that take the browser's place | 69 | 4 + 0 | 3 | 7 | yes |
| `clock.c` | Time & Date, the clock screen | 399 | 1 + 1 | 2 | 3 | yes |
| `diskuse.c` | The Storage screen | 299 | 1 + 1 | 2 | 4 | yes |
| `grid.c` | Home's Music panel: the grid of covers | 534 | 4 + 0 | 2 | 2 | yes |
| `legal.c` | Legal Notices | 304 | 1 + 1 | 2 | 4 | yes |
| `trackinfo.c` | Track Info and Album Info | 307 | 1 + 1 | 2 | 8 | yes |
| `usbscreen.c` | The full-screen states the interface draws with the browser out of the way | 756 | 10 + 0 | 2 | 4 | yes |
| `langs.c` | The language screen | 129 | 2 + 0 | 1 | 3 | yes |

31 modules, 570 exports, 225 dependencies, 51 mutual pairs; largest tangle: 29 modules; 0 exports with no user outside their file.

## Who uses whom

In brackets, how many of the other module's symbols it uses;
`deps.py why A B` names them.

| Module | Uses |
|---|---|
| `addtracks.c` | `playlists.c` (7), `loaders.c` (1), `shell.c` (1) |
| `art.c` | `widgets.c` (9), `shell.c` (8), `stats.c` (7), `loaders.c` (5), `home.c` (3), `drive.c` (1), `launch.c` (1), `npdraw.c` (1), `playlists.c` (1) |
| `chrome.c` | `widgets.c` (14), `shell.c` (5), `layout.c` (3), `art.c` (2), `addtracks.c` (1), `home.c` (1), `rows.c` (1) |
| `clock.c` | `widgets.c` (14), `scene.c` (2), `shell.c` (2) |
| `diskuse.c` | `widgets.c` (6), `scene.c` (2), `shell.c` (2), `rows.c` (1) |
| `drive.c` | `art.c` (4), `stats.c` (1) |
| `eq.c` | `widgets.c` (14), `shell.c` (3), `scene.c` (2), `input.c` (1), `stats.c` (1) |
| `genres.c` | `shell.c` (2) |
| `grid.c` | `art.c` (16), `widgets.c` (3) |
| `home.c` | `loaders.c` (17), `widgets.c` (11), `art.c` (7), `shell.c` (7), `stats.c` (5), `layout.c` (3), `queue.c` (3), `drive.c` (2), `shows.c` (2), `chrome.c` (1), `grid.c` (1), `input.c` (1), `npdraw.c` (1), `playlists.c` (1), `rows.c` (1) |
| `input.c` | `shell.c` (41), `playlists.c` (26), `queue.c` (16), `loaders.c` (15), `prefs.c` (11), `scene.c` (11), `addtracks.c` (8), `home.c` (8), `launch.c` (8), `npdraw.c` (6), `stats.c` (6), `art.c` (5), `shows.c` (5), `widgets.c` (4), `chrome.c` (3), `eq.c` (2), `keyboard.c` (2), `langs.c` (2), `layout.c` (2), `clock.c` (1), `diskuse.c` (1), `drive.c` (1), `legal.c` (1), `marks.c` (1), `rows.c` (1), `trackinfo.c` (1), `usbscreen.c` (1), `views.c` (1) |
| `keyboard.c` | `widgets.c` (13), `scene.c` (2), `input.c` (1), `shell.c` (1) |
| `langs.c` | `shell.c` (9), `prefs.c` (2), `chrome.c` (1) |
| `launch.c` | `loaders.c` (6), `shell.c` (6), `art.c` (5), `scene.c` (5), `stats.c` (5), `chrome.c` (1), `input.c` (1), `npdraw.c` (1), `playlists.c` (1), `queue.c` (1) |
| `layout.c` | `widgets.c` (6), `shell.c` (5), `addtracks.c` (1), `chrome.c` (1), `home.c` (1), `loaders.c` (1) |
| `legal.c` | `widgets.c` (8), `shell.c` (3), `scene.c` (2), `input.c` (1) |
| `loaders.c` | `shell.c` (6), `art.c` (3), `genres.c` (2), `marks.c` (2), `stats.c` (2), `npdraw.c` (1) |
| `marks.c` |  |
| `npdraw.c` | `widgets.c` (13), `queue.c` (6), `launch.c` (5), `loaders.c` (5), `prefs.c` (3), `input.c` (2), `shell.c` (2), `eq.c` (1), `layout.c` (1), `rows.c` (1), `scene.c` (1) |
| `playlists.c` | `shell.c` (17), `loaders.c` (6), `art.c` (2), `scene.c` (2), `chrome.c` (1), `input.c` (1), `keyboard.c` (1), `queue.c` (1) |
| `prefs.c` | `rows.c` (2), `npdraw.c` (1), `shell.c` (1) |
| `queue.c` | `playlists.c` (8), `loaders.c` (5), `shell.c` (5), `scene.c` (3), `drive.c` (2), `launch.c` (1), `npdraw.c` (1), `stats.c` (1), `widgets.c` (1) |
| `rows.c` | `widgets.c` (31), `shell.c` (17), `addtracks.c` (5), `loaders.c` (5), `prefs.c` (4), `layout.c` (3), `playlists.c` (3), `art.c` (2), `queue.c` (2), `eq.c` (1), `genres.c` (1), `home.c` (1), `npdraw.c` (1), `scene.c` (1), `stats.c` (1) |
| `scene.c` | `widgets.c` (21), `layout.c` (15), `shell.c` (13), `chrome.c` (8), `launch.c` (8), `npdraw.c` (7), `home.c` (6), `art.c` (5), `stats.c` (5), `loaders.c` (4), `rows.c` (4), `addtracks.c` (1), `playlists.c` (1), `views.c` (1) |
| `shell.c` | `widgets.c` (36), `stats.c` (24), `art.c` (20), `launch.c` (16), `loaders.c` (16), `playlists.c` (11), `chrome.c` (10), `input.c` (9), `home.c` (8), `queue.c` (8), `layout.c` (7), `scene.c` (7), `prefs.c` (6), `npdraw.c` (4), `shows.c` (4), `grid.c` (3), `usbscreen.c` (3), `drive.c` (2), `marks.c` (2), `views.c` (2), `addtracks.c` (1), `rows.c` (1) |
| `shows.c` | `loaders.c` (16), `shell.c` (7), `home.c` (3), `art.c` (2), `chrome.c` (1), `input.c` (1), `marks.c` (1), `npdraw.c` (1) |
| `stats.c` | `art.c` (3), `widgets.c` (3), `npdraw.c` (1), `scene.c` (1) |
| `trackinfo.c` | `widgets.c` (13), `loaders.c` (5), `shell.c` (4), `scene.c` (2), `genres.c` (1), `input.c` (1), `npdraw.c` (1), `rows.c` (1) |
| `usbscreen.c` | `widgets.c` (22), `chrome.c` (2), `shell.c` (2), `input.c` (1) |
| `views.c` | `clock.c` (1), `diskuse.c` (1), `eq.c` (1), `keyboard.c` (1), `legal.c` (1), `shell.c` (1), `trackinfo.c` (1) |
| `widgets.c` |  |

## Where the documents' names are

Every function, macro and struct a document names between backticks,
and where the sources define it.

| Name | Defined at | Named in |
|---|---|---|
| `addt_close()` | `apps/shell/input.c:438` | FINDINGS |
| `art_log()` | `apps/shell/art.c:2018` | FINDINGS |
| `art_poke()` | `apps/shell/art.c:1826` | ARCHITECTURE |
| `art_thread()` | `apps/shell/art.c:1798` | ARCHITECTURE |
| `art_urgent()` | `apps/shell/art.c:165` | ARCHITECTURE |
| `batt_watch()` | `apps/shell/shell.c:1319` | ARCHITECTURE |
| `battery_trap()` | `bootloader/ipod-s5l87xx.c:318` | NOTES |
| `book_watch()` | `apps/shell/shows.c:212` | ARCHITECTURE |
| `boost()` | `apps/shell/shell.c:108` | ARCHITECTURE |
| `button_get()` | `firmware/drivers/button_queue.c:216` | ARCHITECTURE |
| `CASE()` | `tools/ipod6g/tests/fake.h:80` | AGENTS |
| `charge_watch()` | `apps/shell/shell.c:1422` | ARCHITECTURE |
| `close()` | `tools/ipod6g/tests/fake.c:78` | FINDINGS |
| `col_moving()` | `apps/shell/shell.c:1092` | ARCHITECTURE |
| `col_place()` | `apps/shell/shell.c:1028` | FINDINGS |
| `db_blocked()` | `apps/shell/shell.c:548` | AGENTS, ARCHITECTURE, FINDINGS |
| `db_gen_watch()` | `apps/shell/shell.c:1171` | ARCHITECTURE |
| `db_match()` | `apps/shell/playlists.c:298` | FINDINGS |
| `db_watch()` | `apps/shell/shell.c:1368` | ARCHITECTURE, FINDINGS |
| `dir_key()` | `apps/shell/playlists.c:248` | FINDINGS |
| `disk_for_user()` | `apps/shell/drive.c:73` | ARCHITECTURE |
| `disk_up()` | `apps/shell/drive.c:61` | ARCHITECTURE |
| `draw_column()` | `apps/shell/rows.c:732` | ARCHITECTURE |
| `draw_frame()` | `apps/shell/scene.c:1220` | ARCHITECTURE |
| `ep_marks_step()` | `apps/shell/marks.c:99` | ARCHITECTURE |
| `fill()` | `apps/shell/widgets.c:280` | ARCHITECTURE |
| `go()` | `apps/shell/scene.c:100` | ARCHITECTURE |
| `handle()` | `apps/shell/input.c:1720` | ARCHITECTURE, DECISIONS |
| `handle_event()` | `apps/shell/input.c:1683` | ARCHITECTURE |
| `header_for()` | `apps/shell/shell.c:717` | ARCHITECTURE, FINDINGS |
| `hg_step()` | `apps/shell/grid.c:143` | ARCHITECTURE |
| `hide()` | `apps/shell/shell.c:1308` | ARCHITECTURE |
| `home_scan()` | `apps/shell/home.c:435` | FINDINGS |
| `home_watch()` | `apps/shell/home.c:453` | ARCHITECTURE |
| `is_playlist()` | `apps/shell/playlists.c:60` | FINDINGS |
| `kb_pass()` | `apps/shell/keyboard.c:583` | ARCHITECTURE |
| `launch_ask()` | `apps/shell/launch.c:271` | ARCHITECTURE |
| `launch_cancel()` | `apps/shell/launch.c:112` | ARCHITECTURE |
| `launch_fail()` | `apps/shell/launch.c:177` | ARCHITECTURE |
| `launch_job()` | `apps/shell/launch.c:135` | ARCHITECTURE |
| `launch_run()` | `apps/shell/launch.c:192` | ARCHITECTURE |
| `light_step()` | `apps/shell/npdraw.c:101` | ARCHITECTURE |
| `list_thumb()` | `apps/shell/rows.c:648` | FINDINGS |
| `load_column()` | `apps/shell/shell.c:554` | ARCHITECTURE, FINDINGS |
| `load_fonts()` | `apps/shell/widgets.c:151` | ARCHITECTURE |
| `load_keep()` | `apps/shell/shell.c:1039` | FINDINGS |
| `load_note()` | `apps/shell/stats.c:147` | ARCHITECTURE |
| `load_pltracks()` | `apps/shell/playlists.c:753` | FINDINGS |
| `load_tags()` | `apps/shell/loaders.c:82` | ARCHITECTURE |
| `loads_log()` | `apps/shell/stats.c:156` | FINDINGS |
| `makeup_step()` | `apps/shell/shell.c:1006` | ARCHITECTURE |
| `panel_open()` | `apps/shell/prefs.c:389` | ARCHITECTURE |
| `path_hash()` | `apps/shell/playlists.c:259` | FINDINGS |
| `pend_watch()` | `apps/shell/launch.c:207` | ARCHITECTURE |
| `pick_open()` | `apps/shell/playlists.c:1099` | FINDINGS |
| `pl_append()` | `apps/shell/playlists.c:986` | FINDINGS |
| `pl_count()` | `apps/shell/playlists.c:851` | FINDINGS |
| `pl_create()` | `apps/shell/playlists.c:927` | FINDINGS |
| `pl_keep()` | `apps/shell/playlists.c:174` | FINDINGS |
| `pl_line()` | `apps/shell/playlists.c:89` | FINDINGS |
| `pl_name_late()` | `apps/shell/playlists.c:714` | FINDINGS |
| `pl_name_now()` | `apps/shell/playlists.c:732` | FINDINGS |
| `pl_name_path()` | `apps/shell/playlists.c:833` | FINDINGS |
| `pl_open()` | `apps/shell/playlists.c:82` | FINDINGS |
| `pl_path()` | `apps/shell/shell.c:1083` | FINDINGS |
| `pl_paths()` | `apps/shell/playlists.c:1064` | FINDINGS |
| `pl_plain()` | `apps/shell/playlists.c:155` | FINDINGS |
| `pl_reload()` | `apps/shell/playlists.c:867` | FINDINGS |
| `pl_resolve()` | `apps/shell/playlists.c:185` | FINDINGS |
| `pl_rewrite()` | `apps/shell/playlists.c:1362` | FINDINGS |
| `pl_rows()` | `apps/shell/playlists.c:474` | FINDINGS |
| `pl_sync()` | `apps/shell/playlists.c:890` | FINDINGS |
| `plf_hit()` | `apps/shell/playlists.c:605` | FINDINGS |
| `plf_start()` | `apps/shell/playlists.c:703` | FINDINGS |
| `plf_step()` | `apps/shell/playlists.c:613` | ARCHITECTURE, FINDINGS |
| `plf_stop()` | `apps/shell/playlists.c:581` | ARCHITECTURE, FINDINGS |
| `plload_log()` | `apps/shell/playlists.c:286` | FINDINGS |
| `pod_watch()` | `apps/shell/shows.c:128` | ARCHITECTURE |
| `prow_setting()` | `apps/shell/prefs.c:300` | ARCHITECTURE |
| `q_save_done()` | `apps/shell/playlists.c:1562` | FINDINGS |
| `qm_open_for()` | `apps/shell/input.c:966` | FINDINGS |
| `queue_step()` | `apps/shell/queue.c:140` | ARCHITECTURE |
| `queue_title()` | `apps/shell/queue.c:112` | FINDINGS |
| `rbfs_rename()` | `firmware/common/file.c:1010` | FINDINGS |
| `recent_sync()` | `apps/shell/shell.c:275` | ARCHITECTURE, DECISIONS, FINDINGS |
| `remove()` | `tools/ipod6g/tests/fake.c:90` | FINDINGS |
| `rename()` | `tools/ipod6g/tests/fake.c:91` | FINDINGS |
| `resume_find()` | `apps/shell/launch.c:390` | ARCHITECTURE |
| `review_fill()` | `apps/shell/addtracks.c:136` | FINDINGS |
| `root_menu()` | `apps/root_menu.c:966` | ARCHITECTURE |
| `row_cover_of()` | `apps/shell/scene.c:144` | FINDINGS |
| `row_fit()` | `apps/shell/rows.c:105` | FINDINGS |
| `run()` | `apps/shell/shell.c:1437` | ARCHITECTURE |
| `scene_capture()` | `apps/shell/scene.c:818` | ARCHITECTURE |
| `screen_helper_setfont()` | `apps/screen_access.c:58` | AGENTS |
| `session_end()` | `apps/shell/stats.c:537` | ARCHITECTURE |
| `session_frame()` | `apps/shell/stats.c:433` | ARCHITECTURE |
| `setup()` | `apps/shell/shell.c:1219` | ARCHITECTURE |
| `shell_screen()` | `apps/shell/shell.c:1985` | ARCHITECTURE |
| `shell_shutdown()` | `apps/shell/shell.c:1883` | ARCHITECTURE |
| `show()` | `apps/shell/shell.c:1280` | ARCHITECTURE |
| `slot()` | `apps/shell/layout.c:289` | ARCHITECTURE |
| `snd_arm()` | `apps/shell/stats.c:94` | ARCHITECTURE |
| `snd_heard()` | `apps/shell/stats.c:115` | ARCHITECTURE |
| `snd_start()` | `apps/shell/launch.c:41` | ARCHITECTURE |
| `sound_log()` | `apps/shell/stats.c:71` | FINDINGS |
| `stor_pass()` | `apps/shell/diskuse.c:274` | ARCHITECTURE |
| `struct plload` | `apps/shell/playlists.c:281` | FINDINGS |
| `struct plreader` | `apps/shell/playlists.h:107` | FINDINGS |
| `struct plscan` | `apps/shell/playlists.c:1278` | FINDINGS |
| `struct shell_ui` | `apps/shell/shell_internal.h:351` | ARCHITECTURE |
| `struct view` | `apps/shell/views.h:43` | ARCHITECTURE |
| `sw_step()` | `apps/shell/home.c:517` | ARCHITECTURE |
| `sw_stop()` | `apps/shell/home.c:343` | ARCHITECTURE |
| `t_append()` | `tools/ipod6g/tests/t_playlists.c:414` | FINDINGS |
| `t_reads()` | `tools/ipod6g/tests/t_playlists.c:521` | FINDINGS |
| `t_resolve()` | `tools/ipod6g/tests/t_playlists.c:46` | FINDINGS |
| `t_told()` | `tools/ipod6g/tests/t_playlists.c:488` | FINDINGS |
| `tagcache_search()` | `tools/ipod6g/tests/fake.c:151` | FINDINGS |
| `text()` | `apps/shell/widgets.c:318` | ARCHITECTURE |
| `toast_frame()` | `apps/shell/chrome.c:159` | ARCHITECTURE |
| `track_key()` | `apps/shell/art.c:213` | FINDINGS |
| `update()` | `apps/shell/shell.c:1116` | ARCHITECTURE |
| `view_draw()` | `apps/shell/views.c:51` | ARCHITECTURE |
| `view_handle()` | `apps/shell/views.c:43` | ARCHITECTURE |
| `view_moving()` | `apps/shell/views.c:56` | ARCHITECTURE |
| `views_step()` | `apps/shell/views.c:62` | ARCHITECTURE |
| `wd_note()` | `apps/shell/stats.c:501` | ARCHITECTURE |
| `wd_watch()` | `apps/shell/stats.c:252` | ARCHITECTURE |
| `wheel_status()` | `firmware/target/arm/ipod/button-clickwheel.c:336` | NOTES |
| `write_log()` | `apps/shell/stats.c:585` | ARCHITECTURE, FINDINGS |
