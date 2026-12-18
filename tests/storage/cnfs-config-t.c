/* Check the parsing of the cycbuff size in cycbuff.conf. */

#include "portable/system.h"

#define LIBTEST_NEW_FORMAT 1
#include "tap/basic.h"
#include "tap/messages.h"

#include "../../storage/cnfs/cnfs.c"

/* Sizes that are not a plain positive number of KB up to 64 TB. */
static const char *const bad_sizes[] = {
    "0",
    "",
    "-1",
    "+2",
    "2k",
    "2 x",
    "0x10",
    "99999999999999999999999",
    "68719476737",   /* One KB over 64 TB. */
    "1099511627776", /* 1 TB given in bytes instead of KB. */
};

/* The scratch file standing in for the cycbuff. */
static char path[] = "cnfs-XXXXXX";

/* Parse a cycbuff line for path and return whether it was accepted. */
static bool
parse(const char *name, const char *size)
{
    char *line;
    bool status;

    xasprintf(&line, "%s:%s:%s", name, path, size);
    status = CNFSparse_part_line(line);
    free(line);
    return status;
}

int
main(void)
{
    CYCBUFF *cycbuff;
    char name[CNFSMAXCYCBUFFNAME];
    char lookup[] = "ok";
    char *expected;
    size_t i;
    int fd;

    plan(7 + ARRAY_SIZE(bad_sizes) + 1);

    /* A 2 KB regular file stands in for the cycbuff. */
    fd = mkstemp(path);
    if (fd < 0)
        sysbail("cannot create %s", path);
    if (ftruncate(fd, 2048) < 0) {
        unlink(path);
        sysbail("cannot size %s", path);
    }
    close(fd);

    errors_capture();
    SMopenmode = true;
    ok(parse("ok", "2"), "size matching the file is accepted");
    cycbuff = CNFSgetcycbuffbyname(lookup);
    ok(cycbuff != NULL && cycbuff->len == 2048, "size is read in KB");
    ok(parse("blank", " 2 \r"), "blanks around the size are accepted");
    ok(parse("small", "4"), "size larger than the file is accepted");
    xasprintf(&expected,
              "CNFS: file '%s' is smaller than the size configured for"
              " 'small' cycbuff\n",
              path);
    is_string(expected, errors, "writer reports a file smaller than its size");
    free(expected);
    free(errors);
    errors = NULL;
    SMopenmode = false;
    ok(parse("quiet", "4"), "reader accepts a file smaller than its size");
    ok(errors == NULL, "reader does not report it");

    for (i = 0; i < ARRAY_SIZE(bad_sizes); i++) {
        snprintf(name, sizeof(name), "bad%lu", (unsigned long) i);
        ok(!parse(name, bad_sizes[i]), "size '%s' is rejected", bad_sizes[i]);
    }

    /* 64 TB only fits in a 64-bit off_t. */
    if (sizeof(off_t) < 8)
        skip("64 TB does not fit in off_t");
    else
        ok(parse("max", "68719476736"), "size of 64 TB is accepted");

    unlink(path);
    errors_uncapture();
    free(errors);
    errors = NULL;
    CNFScleancycbuff();
    return 0;
}
