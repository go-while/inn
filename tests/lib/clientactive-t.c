/* Check LIST data before it is copied to a local active file. */

#define LIBTEST_NEW_FORMAT 1

#include "portable/system.h"

#include "inn/libinn.h"
#include "tap/basic.h"

static FILE *
read_list(char *path, const char *reply, size_t length)
{
    FILE *input, *output, *result;

    input = tmpfile();
    output = tmpfile();
    if (input == NULL || output == NULL)
        sysbail("cannot create temporary stream");
    if (fwrite(reply, 1, length, input) != length)
        sysbail("cannot write LIST response");
    rewind(input);
    result = CA_listopen(path, input, output, NULL);
    fclose(input);
    fclose(output);
    return result;
}

int
main(void)
{
    static const char good[] = "215 list follows\r\n"
                               "example.a 10 1 =example.b\r\n.\r\n";
    static const char bad[] = "215 list follows\r\n"
                              "example.a 10 1 =example.b\0extra\r\n.\r\n";
    char *root, *path;
    char line[128];
    int fd;
    FILE *active;

    plan(3);
    root = test_tmpdir();
    path = concat(root, "/clientactive-XXXXXX", (const char *) 0);
    fd = mkstemp(path);
    if (fd < 0)
        sysbail("cannot create active file");
    close(fd);
    active = read_list(path, good, sizeof(good) - 1);
    if (active == NULL || fgets(line, sizeof(line), active) == NULL)
        sysbail("cannot read active file");
    is_string("example.a 10 1 =example.b\n", line, "copy complete alias");
    ok(getc(active) == EOF, "omit LIST terminator");
    fclose(active);

    active = read_list(path, bad, sizeof(bad) - 1);
    ok(active == NULL, "reject embedded NUL before copying a shortened alias");
    if (active != NULL)
        fclose(active);
    unlink(path);
    free(path);
    test_tmpdir_free(root);
    return 0;
}
