/*
**  Test suite for the tradindexed group index.
**
**  Written by Kevin Bowling in 2026.
*/

#define LIBTEST_NEW_FORMAT 1

#include "portable/system.h"

#include <errno.h>
#include <limits.h>
#include <sys/stat.h>

#include "inn/innconf.h"
#include "inn/libinn.h"
#include "tap/basic.h"
#include "tap/messages.h"

/* Where to move the index once the next rename puts it in place. */
static char *hide_index;
static char *hidden_index;

/*
**  Rename a file.  When hide_index is set, move the renamed file aside and
**  put a directory in its place, so that the repack renames its new index
**  into place but cannot reopen it.
*/
static int
test_rename(const char *from, const char *to)
{
    if (rename(from, to) < 0)
        return -1;
    if (hide_index != NULL) {
        if (rename(to, hide_index) < 0 || mkdir(to, 0755) < 0)
            sysbail("cannot hide %s", to);
        hidden_index = bstrdup(to);
    }
    return 0;
}

#define rename test_rename
#include "../../storage/tradindexed/tdx-data.c"
#undef rename
#include "../../storage/tradindexed/tdx-group.c"

static void
test_entry_count(void)
{
    uintmax_t bytes;
    off_t size;
    bool valid;
    int count, oerrno;

    bytes = sizeof(struct group_header)
            + ((uintmax_t) INT_MAX + 1) * sizeof(struct group_entry);
    size = (off_t) bytes;
    if (size < 0 || (uintmax_t) size != bytes) {
        skip_block(4, "off_t cannot represent the oversized test index");
        return;
    }
    ok(tdx_index_entry_count(sizeof(struct group_header), &count),
       "accept an empty index");
    is_int(0, count, "empty index has no entries");
    errno = 0;
    valid = tdx_index_entry_count(size, &count);
    oerrno = errno;
    ok(!valid, "reject an index with more than INT_MAX entries");
    is_int(EOVERFLOW, oerrno, "oversized entry count sets errno");
}

/* Store an article whose overview data is its number. */
static bool
add_article(struct group_index *index, struct group_entry *entry,
            struct group_data *data, ARTNUM number)
{
    struct article article;
    char text[32];

    memset(&article, 0, sizeof(article));
    snprintf(text, sizeof(text), "%lu", number);
    article.number = number;
    article.overview = text;
    article.overlen = strlen(text);
    return tdx_data_add(index, entry, data, &article);
}

/* Search the whole group and list each number with its overview data. */
static void
search_group(struct group_index *index, struct group_entry *entry,
             char *result, size_t size)
{
    struct group_data *data;
    struct search *search;
    struct article article;
    size_t length;

    *result = '\0';
    data = tdx_data_open(index, "example.pack", entry);
    if (data == NULL)
        return;
    search = tdx_search_open(data, 1, entry->high, entry->high);
    if (search == NULL) {
        tdx_data_close(data);
        return;
    }
    while (tdx_search(search, &article)) {
        length = strlen(result);
        snprintf(result + length, size - length, "%s%lu:%.*s",
                 length > 0 ? " " : "", article.number, (int) article.overlen,
                 article.overview);
    }
    tdx_search_close(search);
}

/*
**  Repack a group when the new index is renamed into place but cannot be
**  reopened.  The group entry has to keep the base and inode of the new
**  index, the cached data must not use the old index with the new base, and
**  the next add has to reopen it.
*/
static void
test_pack_reopen(void)
{
    struct group_index *index;
    struct group_entry *entry;
    struct group_data *data;
    struct stat st;
    char *root, *dir, *path;
    char result[256];
    const char *files[] = {"group.index", "e/p/example.pack.IDX",
                           "e/p/example.pack.DAT", "e/p", "e"};
    size_t i;

    root = test_tmpdir();
    dir = concat(root, "/tdx-XXXXXX", (char *) 0);
    if (mkdtemp(dir) == NULL)
        sysbail("cannot create %s", dir);
    innconf = bcalloc_type(1, struct innconf);
    innconf->pathoverview = dir;
    innconf->tradindexedmmap = true;

    index = tdx_index_open(true);
    if (index == NULL || !tdx_index_add(index, "example.pack", 0, 0, "y"))
        bail("cannot create example.pack");
    entry = tdx_index_entry(index, "example.pack");
    if (entry == NULL)
        bail("cannot find example.pack");
    data = tdx_data_open(index, "example.pack", entry);
    if (data == NULL)
        bail("cannot open example.pack");
    if (!add_article(index, entry, data, 200)
        || !add_article(index, entry, data, 201))
        bail("cannot add articles to example.pack");
    if (tdx_article_entry(data, 201, entry->high) == NULL)
        bail("cannot find article 201");

    /* Article 10 is below the base, so it needs a repack. */
    hide_index = concat(data->path, ".IDX-HIDDEN", (char *) 0);
    errors_capture();
    ok(!add_article(index, entry, data, 10), "add fails if reopen fails");

    /* With the new base, article 129 would be the old slot of article 200. */
    ok(tdx_article_entry(data, 129, entry->high) == NULL,
       "cached data does not use the old index");
    errors_uncapture();
    free(errors);
    errors = NULL;
    if (hidden_index == NULL)
        bail("repack did not rename the index");
    if (rmdir(hidden_index) < 0 || rename(hide_index, hidden_index) < 0)
        sysbail("cannot restore %s", hidden_index);
    free(hide_index);
    hide_index = NULL;
    is_int(1, entry->base, "entry keeps the base of the new index");
    if (stat(hidden_index, &st) < 0)
        sysbail("cannot stat %s", hidden_index);
    ok(entry->indexinode == st.st_ino, "entry keeps the new index inode");

    /* The next add must reopen the new index. */
    errors_capture();
    ok(add_article(index, entry, data, 10), "next add succeeds");
    errors_uncapture();
    free(errors);
    errors = NULL;
    search_group(index, entry, result, sizeof(result));
    is_string("10:10 200:200 201:201", result, "search finds every article");

    tdx_data_close(data);
    tdx_index_close(index);
    free(hidden_index);
    for (i = 0; i < ARRAY_SIZE(files); i++) {
        path = concat(dir, "/", files[i], (char *) 0);
        if (remove(path) < 0)
            sysdiag("cannot remove %s", path);
        free(path);
    }
    if (rmdir(dir) < 0)
        sysdiag("cannot remove %s", dir);
    free(dir);
    free(innconf);
    innconf = NULL;
    test_tmpdir_free(root);
}

int
main(void)
{
    plan(4 + 6);
    test_entry_count();
    test_pack_reopen();
    return 0;
}
