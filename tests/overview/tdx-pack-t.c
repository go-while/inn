/*
**  Test that a tradindexed repack starts from an empty index.
**
**  A failed rename at the end of expireover or tdx-util -R, or one of them
**  being killed, can leave a group's IDX-NEW file behind.  Repacking the
**  group to a lower base must not carry the entries of that file into the
**  new index.
*/

#define LIBTEST_NEW_FORMAT 1

#include "portable/system.h"

#include <fcntl.h>
#include <sys/stat.h>

#include "inn/innconf.h"
#include "inn/libinn.h"
#include "inn/options.h"
#include "inn/overview.h"
#include "inn/storage.h"
#include "tap/basic.h"

#include "../../storage/tradindexed/tdx-private.h"
#include "../../storage/tradindexed/tdx-structure.h"

/* The first article sets the base to HIGH_ART - 128.  LOW_ART is more than
   128 below that base, so adding it repacks the index to base LOW_ART - 128.
   The stale file has more entries than the repacked index. */
#define GROUP         "example.test"
#define HIGH_ART      1000
#define LOW_ART       500
#define NEW_BASE      (LOW_ART - 128)
#define STALE_ENTRIES 1024

static const TOKEN faketoken = {1, 1, ""};

/* Build an innconf struct with only the settings tradindexed uses. */
static void
fake_innconf(const char *path)
{
    innconf = xcalloc(1, sizeof(*innconf));
    innconf->enableoverview = true;
    innconf->keepmmappedthreshold = 1024;
    innconf->overcachesize = 20;
    innconf->ovmethod = xstrdup("tradindexed");
    innconf->pathoverview = xstrdup(path);
    innconf->tradindexedmmap = true;
}

static bool
add_article(struct overview *overview, ARTNUM number)
{
    static const char data[] = "Subject\tFrom\tDate\t<id@example.org>\t\t9\t1";
    struct overview_data article;

    article.number = number;
    article.overview = data;
    article.overlen = strlen(data);
    article.token = faketoken;
    article.arrived = number;
    article.expires = 0;
    return overview_add(overview, GROUP, &article);
}

/* Write a stale IDX-NEW whose entries all point into the data file. */
static void
write_stale(const char *path)
{
    struct index_entry entry;
    int fd, i;

    memset(&entry, 0, sizeof(entry));
    entry.offset = 0;
    entry.length = 1;
    entry.arrived = 1;
    entry.token = faketoken;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        sysbail("cannot create %s", path);
    for (i = 0; i < STALE_ENTRIES; i++)
        if (xwrite(fd, &entry, sizeof(entry)) < 0)
            sysbail("cannot write %s", path);
    if (close(fd) < 0)
        sysbail("cannot close %s", path);
}

int
main(void)
{
    struct overview *overview;
    struct overview_group group = {0, 0, 0, NF_FLAG_OK};
    struct overview_data article;
    struct stat st;
    char *root, *ovdir, *command, *idx, *newidx;
    ARTNUM first = 0, last = 0;
    void *search;
    int count = 0;

    plan(6);

    root = test_tmpdir();
    ovdir = concat(root, "/tdx-pack", (char *) 0);
    command = concat("rm -rf '", ovdir, "'", (char *) 0);
    if (system(command) != 0)
        bail("cannot remove %s", ovdir);
    if (mkdir(ovdir, 0755) < 0)
        sysbail("cannot create %s", ovdir);
    idx = concat(ovdir, "/e/t/", GROUP, ".IDX", (char *) 0);
    newidx = concat(idx, "-NEW", (char *) 0);
    fake_innconf(ovdir);

    overview = overview_open(OV_READ | OV_WRITE);
    if (overview == NULL)
        bail("cannot open overview");
    if (!overview_group_add(overview, GROUP, &group))
        bail("cannot add group %s", GROUP);
    ok(add_article(overview, HIGH_ART), "add the first article");
    write_stale(newidx);
    ok(add_article(overview, LOW_ART), "add an article that forces a repack");
    overview_close(overview);

    /* Only the two real articles may be found. */
    overview = overview_open(OV_READ);
    if (overview == NULL)
        bail("cannot reopen overview");
    search = overview_search_open(overview, GROUP, 1, HIGH_ART);
    if (search == NULL)
        bail("cannot search %s", GROUP);
    while (overview_search(overview, search, &article)) {
        if (count == 0)
            first = article.number;
        last = article.number;
        count++;
    }
    overview_search_close(overview, search);
    overview_close(overview);
    is_int(2, count, "repacked index holds only the real articles");
    is_int(LOW_ART, (long) first, "lowest article is the one that was added");
    is_int(HIGH_ART, (long) last, "highest article is the one that was added");

    /* No stale entries are left past the last real article. */
    if (stat(idx, &st) < 0)
        sysbail("cannot stat %s", idx);
    is_int((long) ((HIGH_ART - NEW_BASE + 1) * sizeof(struct index_entry)),
           (long) st.st_size, "repacked index ends at the last article");

    if (system(command) != 0)
        bail("cannot remove %s", ovdir);
    free(newidx);
    free(idx);
    free(command);
    free(ovdir);
    test_tmpdir_free(root);
    return 0;
}
