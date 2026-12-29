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
| `shell.c` | The kernel, and what the interface's files share | 2017 | 45 + 25 | 25 | 22 | yes |
| `widgets.c` | The interface's drawing kit, shared by its screens | 1458 | 57 + 21 | 19 | 0 | no |
| `loaders.c` | Where a column's rows come from, and the walks the panels share | 1066 | 34 + 6 | 14 | 6 | yes |
| `scene.c` | The scene graph and the frame | 1295 | 8 + 6 | 14 | 14 | yes |
| `art.c` | The covers and the thread that loads them | 2191 | 20 + 32 | 13 | 9 | yes |
| `npdraw.c` | Now Playing, Up next over it, and the quick screen | 516 | 15 + 0 | 13 | 11 | yes |
| `input.c` | What a button does | 2008 | 12 + 0 | 11 | 28 | yes |
| `stats.c` | The interface's measurement | 714 | 21 + 22 | 11 | 4 | yes |
| `chrome.c` | The status bar, the title and header, the database's bar in it, and the toasts | 268 | 18 + 0 | 10 | 7 | yes |
| `playlists.c` | The playlists: the catalog, a playlist's tracks, and making them | 1683 | 46 + 5 | 9 | 8 | yes |
| `rows.c` | Rows and the column that stacks them | 909 | 8 + 2 | 9 | 15 | yes |
| `home.c` | The home screen: its menu and the panel beside it | 590 | 8 + 8 | 8 | 15 | yes |
| `layout.c` | The scene's geometry: what each level shows and where it sits | 435 | 21 + 2 | 7 | 6 | yes |
| `queue.c` | Up next, over Now Playing | 322 | 6 + 13 | 7 | 9 | yes |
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

31 modules, 572 exports, 225 dependencies, 51 mutual pairs; largest tangle: 29 modules; 0 exports with no user outside their file.

## Who uses whom

In brackets, how many of the other module's symbols it uses;
`deps.py why A B` names them.

| Module | Uses |
|---|---|
| `addtracks.c` | `playlists.c` (7), `loaders.c` (1), `shell.c` (1) |
| `art.c` | `widgets.c` (9), `shell.c` (8), `stats.c` (7), `loaders.c` (5), `home.c` (3), `playlists.c` (2), `drive.c` (1), `launch.c` (1), `npdraw.c` (1) |
| `chrome.c` | `widgets.c` (14), `shell.c` (5), `layout.c` (3), `art.c` (2), `addtracks.c` (1), `home.c` (1), `rows.c` (1) |
| `clock.c` | `widgets.c` (14), `scene.c` (2), `shell.c` (2) |
| `diskuse.c` | `widgets.c` (6), `scene.c` (2), `shell.c` (2), `rows.c` (1) |
| `drive.c` | `art.c` (4), `stats.c` (1) |
| `eq.c` | `widgets.c` (14), `shell.c` (3), `scene.c` (2), `input.c` (1), `stats.c` (1) |
| `genres.c` | `shell.c` (2) |
| `grid.c` | `art.c` (16), `widgets.c` (3) |
| `home.c` | `loaders.c` (17), `widgets.c` (11), `art.c` (7), `shell.c` (7), `stats.c` (5), `layout.c` (3), `queue.c` (3), `drive.c` (2), `shows.c` (2), `chrome.c` (1), `grid.c` (1), `input.c` (1), `npdraw.c` (1), `playlists.c` (1), `rows.c` (1) |
| `input.c` | `shell.c` (40), `playlists.c` (27), `queue.c` (17), `loaders.c` (15), `prefs.c` (11), `scene.c` (11), `addtracks.c` (8), `home.c` (8), `launch.c` (8), `npdraw.c` (6), `stats.c` (6), `art.c` (5), `shows.c` (5), `widgets.c` (4), `chrome.c` (3), `eq.c` (2), `keyboard.c` (2), `langs.c` (2), `layout.c` (2), `clock.c` (1), `diskuse.c` (1), `drive.c` (1), `legal.c` (1), `marks.c` (1), `rows.c` (1), `trackinfo.c` (1), `usbscreen.c` (1), `views.c` (1) |
| `keyboard.c` | `widgets.c` (13), `scene.c` (2), `input.c` (1), `shell.c` (1) |
| `langs.c` | `shell.c` (9), `prefs.c` (2), `chrome.c` (1) |
| `launch.c` | `loaders.c` (6), `shell.c` (6), `art.c` (5), `scene.c` (5), `stats.c` (5), `chrome.c` (1), `input.c` (1), `npdraw.c` (1), `playlists.c` (1), `queue.c` (1) |
| `layout.c` | `widgets.c` (6), `shell.c` (5), `addtracks.c` (1), `chrome.c` (1), `home.c` (1), `loaders.c` (1) |
| `legal.c` | `widgets.c` (8), `shell.c` (3), `scene.c` (2), `input.c` (1) |
| `loaders.c` | `shell.c` (6), `art.c` (3), `genres.c` (2), `marks.c` (2), `stats.c` (2), `npdraw.c` (1) |
| `marks.c` |  |
| `npdraw.c` | `widgets.c` (13), `queue.c` (6), `launch.c` (5), `loaders.c` (5), `prefs.c` (3), `input.c` (2), `shell.c` (2), `eq.c` (1), `layout.c` (1), `rows.c` (1), `scene.c` (1) |
| `playlists.c` | `shell.c` (16), `loaders.c` (6), `art.c` (2), `scene.c` (2), `chrome.c` (1), `input.c` (1), `keyboard.c` (1), `queue.c` (1) |
| `prefs.c` | `rows.c` (2), `npdraw.c` (1), `shell.c` (1) |
| `queue.c` | `playlists.c` (8), `loaders.c` (5), `shell.c` (5), `scene.c` (3), `drive.c` (2), `launch.c` (1), `npdraw.c` (1), `stats.c` (1), `widgets.c` (1) |
| `rows.c` | `widgets.c` (31), `shell.c` (17), `addtracks.c` (5), `loaders.c` (5), `playlists.c` (4), `prefs.c` (4), `layout.c` (3), `art.c` (2), `queue.c` (2), `eq.c` (1), `genres.c` (1), `home.c` (1), `npdraw.c` (1), `scene.c` (1), `stats.c` (1) |
| `scene.c` | `widgets.c` (21), `layout.c` (15), `shell.c` (12), `chrome.c` (8), `launch.c` (8), `npdraw.c` (7), `home.c` (6), `art.c` (5), `stats.c` (5), `loaders.c` (4), `rows.c` (4), `addtracks.c` (1), `playlists.c` (1), `views.c` (1) |
| `shell.c` | `widgets.c` (36), `stats.c` (24), `art.c` (20), `launch.c` (16), `loaders.c` (16), `chrome.c` (10), `playlists.c` (10), `input.c` (9), `home.c` (8), `queue.c` (8), `layout.c` (7), `scene.c` (7), `prefs.c` (6), `npdraw.c` (4), `shows.c` (4), `grid.c` (3), `usbscreen.c` (3), `drive.c` (2), `marks.c` (2), `views.c` (2), `addtracks.c` (1), `rows.c` (1) |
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
| `art_can()` | `apps/shell/art.c:1514` | FINDINGS |
| `art_exit()` | `apps/shell/art.c:1997` | FINDINGS |
| `art_job()` | `apps/shell/art.c:1658` | FINDINGS |
| `art_load()` | `apps/shell/art.c:796` | FINDINGS |
| `art_log()` | `apps/shell/art.c:2011` | FINDINGS |
| `art_poke()` | `apps/shell/art.c:1819` | ARCHITECTURE |
| `art_thread()` | `apps/shell/art.c:1791` | ARCHITECTURE |
| `art_urgent()` | `apps/shell/art.c:165` | ARCHITECTURE |
| `at_check()` | `apps/shell/input.c:137` | FINDINGS |
| `at_drop()` | `apps/shell/addtracks.c:109` | FINDINGS |
| `at_find()` | `apps/shell/addtracks.c:36` | FINDINGS |
| `at_group()` | `apps/shell/input.c:412` | FINDINGS |
| `batt_watch()` | `apps/shell/shell.c:1312` | ARCHITECTURE |
| `battery_trap()` | `bootloader/ipod-s5l87xx.c:318` | NOTES |
| `book_mark()` | `apps/shell/input.c:719` | FINDINGS |
| `book_watch()` | `apps/shell/shows.c:212` | ARCHITECTURE |
| `boost()` | `apps/shell/shell.c:108` | ARCHITECTURE |
| `button_get()` | `firmware/drivers/button_queue.c:216` | ARCHITECTURE |
| `CASE()` | `tools/ipod6g/tests/fake.h:85` | AGENTS |
| `charge_watch()` | `apps/shell/shell.c:1415` | ARCHITECTURE |
| `col_moving()` | `apps/shell/shell.c:1085` | ARCHITECTURE |
| `db_blocked()` | `apps/shell/shell.c:549` | AGENTS, ARCHITECTURE, FINDINGS |
| `db_gen_watch()` | `apps/shell/shell.c:1164` | ARCHITECTURE, FINDINGS |
| `db_watch()` | `apps/shell/shell.c:1361` | ARCHITECTURE, FINDINGS |
| `disk_for_user()` | `apps/shell/drive.c:73` | ARCHITECTURE |
| `disk_up()` | `apps/shell/drive.c:61` | ARCHITECTURE, FINDINGS |
| `draw_column()` | `apps/shell/rows.c:732` | ARCHITECTURE |
| `draw_frame()` | `apps/shell/scene.c:1220` | ARCHITECTURE |
| `ep_marks_step()` | `apps/shell/marks.c:99` | ARCHITECTURE |
| `ep_set()` | `apps/shell/shows.c:57` | FINDINGS |
| `ep_toggle()` | `apps/shell/shows.c:69` | FINDINGS |
| `fill()` | `apps/shell/widgets.c:280` | ARCHITECTURE |
| `fw_begin()` | `apps/shell/loaders.c:254` | FINDINGS |
| `go()` | `apps/shell/scene.c:100` | ARCHITECTURE |
| `handle()` | `apps/shell/input.c:1720` | ARCHITECTURE, DECISIONS, FINDINGS |
| `handle_event()` | `apps/shell/input.c:1683` | ARCHITECTURE, FINDINGS |
| `header_for()` | `apps/shell/shell.c:718` | ARCHITECTURE |
| `hero_load()` | `apps/shell/art.c:1016` | FINDINGS |
| `hg_step()` | `apps/shell/grid.c:143` | ARCHITECTURE |
| `hide()` | `apps/shell/shell.c:1301` | ARCHITECTURE |
| `home_refresh()` | `apps/shell/input.c:1362` | FINDINGS |
| `home_select()` | `apps/shell/input.c:1454` | FINDINGS |
| `home_watch()` | `apps/shell/home.c:453` | ARCHITECTURE |
| `info_handle()` | `apps/shell/trackinfo.c:245` | FINDINGS |
| `kb_handle()` | `apps/shell/keyboard.c:447` | FINDINGS |
| `kb_pass()` | `apps/shell/keyboard.c:583` | ARCHITECTURE |
| `launch_ask()` | `apps/shell/launch.c:271` | ARCHITECTURE |
| `launch_cancel()` | `apps/shell/launch.c:112` | ARCHITECTURE |
| `launch_fail()` | `apps/shell/launch.c:177` | ARCHITECTURE |
| `launch_job()` | `apps/shell/launch.c:135` | ARCHITECTURE |
| `launch_run()` | `apps/shell/launch.c:192` | ARCHITECTURE |
| `light_step()` | `apps/shell/npdraw.c:101` | ARCHITECTURE |
| `load_column()` | `apps/shell/shell.c:555` | ARCHITECTURE, FINDINGS |
| `load_fonts()` | `apps/shell/widgets.c:151` | ARCHITECTURE |
| `load_note()` | `apps/shell/stats.c:147` | ARCHITECTURE |
| `load_recent()` | `apps/shell/shell.c:466` | FINDINGS |
| `load_tags()` | `apps/shell/loaders.c:82` | ARCHITECTURE |
| `makeup_step()` | `apps/shell/shell.c:1007` | ARCHITECTURE |
| `menu_act()` | `apps/shell/input.c:756` | FINDINGS |
| `menu_confirm()` | `apps/shell/input.c:393` | FINDINGS |
| `menu_enqueue()` | `apps/shell/input.c:677` | FINDINGS |
| `np_resume_open()` | `apps/shell/input.c:1346` | FINDINGS |
| `np_select()` | `apps/shell/input.c:1663` | FINDINGS |
| `open_home()` | `apps/shell/shell.c:1241` | FINDINGS |
| `panel_open()` | `apps/shell/prefs.c:389` | ARCHITECTURE |
| `panel_select()` | `apps/shell/input.c:1127` | FINDINGS |
| `pend_watch()` | `apps/shell/launch.c:207` | ARCHITECTURE |
| `pick_open()` | `apps/shell/playlists.c:1179` | FINDINGS |
| `pl_move_handle()` | `apps/shell/playlists.c:1621` | FINDINGS |
| `pl_rename_done()` | `apps/shell/playlists.c:1297` | FINDINGS |
| `plf_step()` | `apps/shell/playlists.c:695` | ARCHITECTURE |
| `plf_stop()` | `apps/shell/playlists.c:665` | ARCHITECTURE, FINDINGS |
| `pod_watch()` | `apps/shell/shows.c:128` | ARCHITECTURE |
| `pq_capture()` | `apps/shell/shell.c:302` | FINDINGS |
| `pq_play()` | `apps/shell/input.c:77` | FINDINGS |
| `pq_read()` | `apps/shell/shell.c:359` | FINDINGS |
| `pq_select()` | `apps/shell/input.c:119` | FINDINGS |
| `pq_write()` | `apps/shell/shell.c:349` | FINDINGS |
| `prow_setting()` | `apps/shell/prefs.c:300` | ARCHITECTURE |
| `qm_act()` | `apps/shell/input.c:1019` | FINDINGS |
| `qm_open_for()` | `apps/shell/input.c:966` | FINDINGS |
| `queue_new()` | `apps/shell/shell.c:379` | FINDINGS |
| `queue_step()` | `apps/shell/queue.c:149` | ARCHITECTURE |
| `recent_sync()` | `apps/shell/shell.c:275` | ARCHITECTURE, DECISIONS, FINDINGS |
| `resume_find()` | `apps/shell/launch.c:390` | ARCHITECTURE, FINDINGS |
| `root_menu()` | `apps/root_menu.c:966` | ARCHITECTURE |
| `run()` | `apps/shell/shell.c:1430` | ARCHITECTURE, DECISIONS, FINDINGS |
| `scene_build()` | `apps/shell/scene.c:249` | FINDINGS |
| `scene_capture()` | `apps/shell/scene.c:818` | ARCHITECTURE |
| `screen_helper_setfont()` | `apps/screen_access.c:58` | AGENTS |
| `seek_cancel()` | `apps/shell/scene.c:93` | FINDINGS |
| `session_end()` | `apps/shell/stats.c:537` | ARCHITECTURE |
| `session_frame()` | `apps/shell/stats.c:433` | ARCHITECTURE |
| `setup()` | `apps/shell/shell.c:1212` | ARCHITECTURE, DECISIONS |
| `shell_boot()` | `apps/shell/shell.c:1285` | FINDINGS |
| `shell_screen()` | `apps/shell/shell.c:1978` | ARCHITECTURE, FINDINGS |
| `shell_shutdown()` | `apps/shell/shell.c:1876` | ARCHITECTURE, FINDINGS |
| `shell_splash()` | `apps/shell/shell.c:1926` | FINDINGS |
| `show()` | `apps/shell/shell.c:1273` | ARCHITECTURE |
| `show_mark()` | `apps/shell/input.c:736` | FINDINGS |
| `slot()` | `apps/shell/layout.c:289` | ARCHITECTURE |
| `snd_arm()` | `apps/shell/stats.c:94` | ARCHITECTURE |
| `snd_armed()` | `apps/shell/stats.c:104` | FINDINGS |
| `snd_expired()` | `apps/shell/stats.c:107` | FINDINGS |
| `snd_heard()` | `apps/shell/stats.c:115` | ARCHITECTURE |
| `snd_start()` | `apps/shell/launch.c:41` | ARCHITECTURE, FINDINGS |
| `start_level()` | `apps/shell/shell.c:952` | FINDINGS |
| `stor_pass()` | `apps/shell/diskuse.c:274` | ARCHITECTURE, FINDINGS |
| `stor_step()` | `apps/shell/diskuse.c:80` | FINDINGS |
| `stor_stop()` | `apps/shell/diskuse.c:59` | FINDINGS |
| `struct shell_ui` | `apps/shell/shell_internal.h:348` | ARCHITECTURE, FINDINGS |
| `struct view` | `apps/shell/views.h:43` | ARCHITECTURE |
| `sw_step()` | `apps/shell/home.c:517` | ARCHITECTURE |
| `sw_stop()` | `apps/shell/home.c:343` | ARCHITECTURE, FINDINGS |
| `text()` | `apps/shell/widgets.c:318` | ARCHITECTURE |
| `toast_frame()` | `apps/shell/chrome.c:159` | ARCHITECTURE |
| `toast_show()` | `apps/shell/chrome.c:141` | FINDINGS |
| `toast_still()` | `apps/shell/shell.c:1810` | FINDINGS |
| `update()` | `apps/shell/shell.c:1109` | ARCHITECTURE |
| `view_draw()` | `apps/shell/views.c:51` | ARCHITECTURE |
| `view_handle()` | `apps/shell/views.c:43` | ARCHITECTURE |
| `view_moving()` | `apps/shell/views.c:56` | ARCHITECTURE |
| `views_step()` | `apps/shell/views.c:62` | ARCHITECTURE |
| `wd_note()` | `apps/shell/stats.c:501` | ARCHITECTURE |
| `wd_watch()` | `apps/shell/stats.c:252` | ARCHITECTURE |
| `wheel_status()` | `firmware/target/arm/ipod/button-clickwheel.c:336` | NOTES |
| `write_log()` | `apps/shell/stats.c:585` | ARCHITECTURE |
