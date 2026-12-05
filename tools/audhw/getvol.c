/* getvol - read the TV UI volume (0-100) from /Customer/user_setting.db.
 * Source of truth: tbl_SoundSetting.Volume (matches the OSD value).
 * Prints the volume as a plain integer on stdout; exits 1 on any error
 * so callers can fall back to a default.
 * Build: tools/audhw/build_getvol.sh
 */
#include <stdio.h>
#include <sqlite3.h>

int main(void) {
    sqlite3 *db = NULL;
    if (sqlite3_open_v2("/Customer/user_setting.db", &db,
                        SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 1;
    }
    sqlite3_stmt *st = NULL;
    int vol = -1, mute = 0;
    if (sqlite3_prepare_v2(db,
            "SELECT Volume, MUTE_Flag FROM tbl_SoundSetting LIMIT 1",
            -1, &st, NULL) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW) {
        vol = sqlite3_column_int(st, 0);
        mute = sqlite3_column_int(st, 1);
    }
    sqlite3_finalize(st);
    sqlite3_close(db);
    if (vol < 0 || vol > 100) return 1;
    if (mute) fprintf(stderr, "getvol: TV is MUTED (Volume=%d)\n", vol);
    printf("%d\n", vol);
    return 0;
}
