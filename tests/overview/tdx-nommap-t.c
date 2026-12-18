/*
**  Test that a tradindexed reader sees a changed group base.
**
**  A reader caches the data files of the last group it read, and without
**  mmap it also keeps a copy of the group entries read when it opened
**  group.index.  Adding an article below the current base makes the writer
**  repack the group with a lower base, and the first article of an empty
**  group sets its base.  A reader that still used its old entry or its
**  cached files would then miss articles or map article numbers to the wrong
**  index slot.  Check readers with and without mmap.
*/

#define LIBTEST_NEW_FORMAT 1

#include "portable/system.h"

#include <sys/stat.h>
#include <sys/wait.h>

#include "inn/innconf.h"
#include "inn/libinn.h"
#include "inn/messages.h"
#include "inn/ov.h"
#include "tap/basic.h"

#include "../../storage/tradindexed/tdx-private.h"
#include "../../storage/tradindexed/tdx-structure.h"
#include "../../storage/tradindexed/tradindexed.h"

#define GROUP "example.test"
#define EMPTY "example.empty"
#define OVDIR "tdx-nommap-tmp"

/* Add articles to a group with a writable index, which requires mmap, and
   create the group if needed.  Each article gets a token whose first byte
   is the given id. */
static bool
add_articles(const char *group, const ARTNUM *numbers, const char *ids,
             size_t count)
{
    struct group_index *index;
    struct group_entry *entry;
    struct group_data *data;
    struct article article;
    static const char overview[] = "subject\tfrom\n";
    bool okay = true;
    size_t i;

    innconf->tradindexedmmap = true;
    index = tdx_index_open(true);
    if (index == NULL)
        return false;
    if (!tdx_index_add(index, group, 1, 0, "y"))
        okay = false;
    for (i = 0; okay && i < count; i++) {
        entry = tdx_index_entry(index, group);
        data = (entry == NULL) ? NULL : tdx_data_open(index, group, entry);
        if (data == NULL) {
            okay = false;
            break;
        }
        memset(&article, 0, sizeof(article));
        article.number = numbers[i];
        article.overview = overview;
        article.overlen = sizeof(overview) - 1;
        article.token.type = 1;
        article.token.token[0] = ids[i];
        if (!tdx_data_add(index, entry, data, &article))
            okay = false;
        tdx_data_close(data);
    }
    tdx_index_close(index);
    return okay;
}

/* Add articles in another process, so that the reader in this process keeps
   its state.  Both processes are bounded by an alarm. */
static void
add_articles_child(const char *group, const ARTNUM *numbers, const char *ids,
                   size_t count)
{
    pid_t child;
    int status;

    child = fork();
    if (child < 0)
        sysbail("cannot fork");
    if (child == 0) {
        alarm(20);
        _exit(add_articles(group, numbers, ids, count) ? 0 : 1);
    }
    alarm(30);
    if (waitpid(child, &status, 0) != child || !WIFEXITED(status)
        || WEXITSTATUS(status) != 0)
        bail("cannot add articles to %s", group);
    alarm(0);
}

/* Return the token id the reader finds for an article, or 0 if none. */
static char
article_id(const char *group, ARTNUM number)
{
    TOKEN token;

    if (!tradindexed_getartinfo(group, number, &token))
        return 0;
    return token.token[0];
}

/* Run the checks with a reader using mmap or not.  The reader stays open
   while other processes change the groups. */
static void
check_reader(bool use_mmap)
{
    static const ARTNUM first[] = {1000};
    static const ARTNUM second[] = {500, 1001};
    const char *mode = use_mmap ? "mmap" : "no mmap";
    int high = 0;

    if (system("/bin/rm -rf " OVDIR) != 0)
        bail("cannot remove " OVDIR);
    if (mkdir(OVDIR, 0755) < 0)
        sysbail("cannot create " OVDIR);

    /* Store article 1000, which gives the group base 872, and create an
       empty group. */
    if (!add_articles(GROUP, first, "A", 1)
        || !add_articles(EMPTY, NULL, "", 0))
        bail("cannot create the groups");

    /* Open a reader.  Reading article 1000 caches the group. */
    innconf->tradindexedmmap = use_mmap;
    if (!tradindexed_open(OV_READ, 0))
        bail("cannot open the overview for reading");
    is_int('A', article_id(GROUP, 1000), "%s: article 1000 before repack",
           mode);

    /* Add article 500, which is below the base, so the group is repacked
       with base 372, and then article 1001. */
    add_articles_child(GROUP, second, "BC", 2);

    /* The same reader must now use the new entry and the new files.  Ask
       for 1001 first, while the old files of the group are still cached. */
    ok(tradindexed_groupstats(GROUP, NULL, &high, NULL, NULL),
       "%s: group found after the repack", mode);
    is_int(1001, high, "%s: reader sees high water mark 1001", mode);
    is_int('C', article_id(GROUP, 1001), "%s: article 1001 found", mode);
    is_int('B', article_id(GROUP, 500), "%s: article 500 found", mode);
    is_int('A', article_id(GROUP, 1000), "%s: article 1000 found", mode);

    /* Cache the empty group, then give it its first article, which sets its
       base to 872 in the same index file. */
    is_int(0, article_id(EMPTY, 1000), "%s: empty group has no article 1000",
           mode);
    add_articles_child(EMPTY, first, "D", 1);
    is_int('D', article_id(EMPTY, 1000), "%s: first article of group found",
           mode);
    tradindexed_close();
}

int
main(void)
{
    char *config;

    config = test_file_path("data/etc/inn.conf");
    if (config == NULL || !innconf_read(config))
        bail("cannot read test inn.conf");
    test_file_path_free(config);
    free(innconf->pathoverview);
    innconf->pathoverview = xstrdup(OVDIR);
    innconf->nfsreader = false;

    plan(16);
    check_reader(true);
    check_reader(false);

    if (system("/bin/rm -rf " OVDIR) != 0)
        diag("cannot remove " OVDIR);
    innconf_free(innconf);
    return 0;
}
