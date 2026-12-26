/*
 * Generates HDF5 edge-case samples that are awkward to express with h5py:
 * fixed-length string padding modes, unusual encoding markers, opaque and
 * bitfield datatypes, external raw storage, user-visible link variants and
 * group cycles.
 *
 * Build: cc -std=c11 -O2 scripts/gen_special_samples.c -lhdf5 -o /tmp/gen_special
 * Usage: /tmp/gen_special tests/samples/special.h5
 */
#define _POSIX_C_SOURCE 200809L

#include <hdf5.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void fail(const char *what) {
    fprintf(stderr, "gen_special_samples: %s failed\n", what);
    exit(1);
}

static void write_scalar_fixed_string(hid_t file, const char *name, size_t size, H5T_str_t pad,
                                      H5T_cset_t cset, const unsigned char *bytes) {
    hid_t type = H5Tcopy(H5T_C_S1);
    if (type < 0) fail("H5Tcopy C_S1");
    if (H5Tset_size(type, size) < 0) fail("H5Tset_size");
    if (H5Tset_strpad(type, pad) < 0) fail("H5Tset_strpad");
    if (H5Tset_cset(type, cset) < 0) fail("H5Tset_cset");
    hid_t space = H5Screate(H5S_SCALAR);
    if (space < 0) fail("H5Screate scalar");
    hid_t dset = H5Dcreate2(file, name, type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    if (dset < 0) fail("H5Dcreate2 string");
    if (H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, bytes) < 0) fail("H5Dwrite string");
    H5Dclose(dset);
    H5Sclose(space);
    H5Tclose(type);
}

static void write_vlen_string_scalar(hid_t file, const char *name, const char *value) {
    hid_t type = H5Tcopy(H5T_C_S1);
    if (type < 0) fail("H5Tcopy vlen");
    if (H5Tset_size(type, H5T_VARIABLE) < 0) fail("H5Tset_size vlen");
    if (H5Tset_cset(type, H5T_CSET_UTF8) < 0) fail("H5Tset_cset vlen");
    hid_t space = H5Screate(H5S_SCALAR);
    if (space < 0) fail("H5Screate vlen");
    hid_t dset = H5Dcreate2(file, name, type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    if (dset < 0) fail("H5Dcreate2 vlen");
    const char *ptr = value;
    if (H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, &ptr) < 0) fail("H5Dwrite vlen");
    H5Dclose(dset);
    H5Sclose(space);
    H5Tclose(type);
}

static void write_vlen_string_array(hid_t file, const char *name, const char *const *values,
                                    size_t count) {
    hid_t type = H5Tcopy(H5T_C_S1);
    if (type < 0) fail("H5Tcopy vlen array");
    if (H5Tset_size(type, H5T_VARIABLE) < 0) fail("H5Tset_size vlen array");
    if (H5Tset_cset(type, H5T_CSET_UTF8) < 0) fail("H5Tset_cset vlen array");
    hsize_t dims[1] = {(hsize_t)count};
    hid_t space = H5Screate_simple(1, dims, NULL);
    if (space < 0) fail("H5Screate_simple vlen array");
    hid_t dset = H5Dcreate2(file, name, type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    if (dset < 0) fail("H5Dcreate2 vlen array");
    if (H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, values) < 0) fail("H5Dwrite vlen array");
    H5Dclose(dset);
    H5Sclose(space);
    H5Tclose(type);
}

static void write_fixed_string_array(hid_t file, const char *name, size_t size, H5T_cset_t cset,
                                     size_t count, const unsigned char *bytes) {
    hid_t type = H5Tcopy(H5T_C_S1);
    if (type < 0) fail("H5Tcopy array");
    if (H5Tset_size(type, size) < 0) fail("H5Tset_size array");
    if (H5Tset_strpad(type, H5T_STR_NULLPAD) < 0) fail("H5Tset_strpad array");
    if (H5Tset_cset(type, cset) < 0) fail("H5Tset_cset array");
    hsize_t dims[1] = {(hsize_t)count};
    hid_t space = H5Screate_simple(1, dims, NULL);
    if (space < 0) fail("H5Screate_simple str array");
    hid_t dset = H5Dcreate2(file, name, type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    if (dset < 0) fail("H5Dcreate2 str array");
    if (H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, bytes) < 0) fail("H5Dwrite str array");
    H5Dclose(dset);
    H5Sclose(space);
    H5Tclose(type);
}

static void add_string_attr(hid_t obj, const char *name, size_t size, H5T_str_t pad,
                            H5T_cset_t cset, const unsigned char *bytes) {
    hid_t type = H5Tcopy(H5T_C_S1);
    if (type < 0) fail("H5Tcopy attr");
    if (H5Tset_size(type, size) < 0) fail("H5Tset_size attr");
    if (H5Tset_strpad(type, pad) < 0) fail("H5Tset_strpad attr");
    if (H5Tset_cset(type, cset) < 0) fail("H5Tset_cset attr");
    hid_t space = H5Screate(H5S_SCALAR);
    if (space < 0) fail("H5Screate attr");
    hid_t attr = H5Acreate2(obj, name, type, space, H5P_DEFAULT, H5P_DEFAULT);
    if (attr < 0) fail("H5Acreate2 attr");
    if (H5Awrite(attr, type, bytes) < 0) fail("H5Awrite attr");
    H5Aclose(attr);
    H5Sclose(space);
    H5Tclose(type);
}

static void add_vlen_attr(hid_t obj, const char *name, const char *value) {
    hid_t type = H5Tcopy(H5T_C_S1);
    if (type < 0) fail("H5Tcopy vlen attr");
    if (H5Tset_size(type, H5T_VARIABLE) < 0) fail("H5Tset_size vlen attr");
    if (H5Tset_cset(type, H5T_CSET_UTF8) < 0) fail("H5Tset_cset vlen attr");
    hid_t space = H5Screate(H5S_SCALAR);
    if (space < 0) fail("H5Screate vlen attr");
    hid_t attr = H5Acreate2(obj, name, type, space, H5P_DEFAULT, H5P_DEFAULT);
    if (attr < 0) fail("H5Acreate2 vlen attr");
    const char *ptr = value;
    if (H5Awrite(attr, type, &ptr) < 0) fail("H5Awrite vlen attr");
    H5Aclose(attr);
    H5Sclose(space);
    H5Tclose(type);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s output.h5\n", argv[0]);
        return 2;
    }
    const char *output = argv[1];

    /* External raw storage path is stored relative to the sample directory. */
    char *dir = strdup(output);
    if (!dir) return 1;
    char *slash = strrchr(dir, '/');
    const char *base = output;
    if (slash) {
        *slash = '\0';
        base = slash + 1;
        if (chdir(dir) != 0) {
            fprintf(stderr, "cannot chdir to %s\n", dir);
            return 1;
        }
    }
    remove("raw_external.bin");
    (void)base;

    hid_t file = H5Fcreate(output, H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
    if (file < 0) fail("H5Fcreate");

    /* Fixed-length string padding variants. */
    {
        const unsigned char nullterm[8] = {'a', 'b', 'c', 0, 'X', 'Y', 'Z', 0};
        const unsigned char nullpad[8] = {'a', 'b', 'c', 0, 0, 0, 0, 0};
        const unsigned char spacepad[8] = {'a', 'b', 'c', ' ', ' ', ' ', ' ', ' '};
        write_scalar_fixed_string(file, "fixed_nullterm", 8, H5T_STR_NULLTERM, H5T_CSET_ASCII,
                                  nullterm);
        write_scalar_fixed_string(file, "fixed_nullpad", 8, H5T_STR_NULLPAD, H5T_CSET_ASCII,
                                  nullpad);
        write_scalar_fixed_string(file, "fixed_spacepad", 8, H5T_STR_SPACEPAD, H5T_CSET_ASCII,
                                  spacepad);
    }
    {
        /* "中文" is 6 UTF-8 bytes, padded to 12 with NUL. */
        unsigned char chinese[16];
        memset(chinese, 0, sizeof(chinese));
        const unsigned char zh[6] = {0xE4, 0xB8, 0xAD, 0xE6, 0x96, 0x87};
        memcpy(chinese, zh, 6);
        write_scalar_fixed_string(file, "fixed_utf8_chinese", 12, H5T_STR_NULLPAD, H5T_CSET_UTF8,
                                  chinese);
        /* Same bytes but declared ASCII: character-set marker mismatch. */
        write_scalar_fixed_string(file, "fixed_ascii_mismatch", 12, H5T_STR_NULLPAD, H5T_CSET_ASCII,
                                  chinese);
    }
    {
        const unsigned char invalid[8] = {0xFF, 0xFE, 'A', 'B', 0, 0, 0, 0};
        write_scalar_fixed_string(file, "fixed_invalid_utf8", 8, H5T_STR_NULLPAD, H5T_CSET_UTF8,
                                  invalid);
    }
    {
        /* Space padded with an embedded NUL before trailing spaces. */
        const unsigned char embedded[8] = {'a', 'b', 0, 'c', 'd', ' ', ' ', ' '};
        write_scalar_fixed_string(file, "fixed_embedded_nul_spacepad", 8, H5T_STR_SPACEPAD,
                                  H5T_CSET_ASCII, embedded);
    }
    {
        /* Full 4 bytes without terminator in a NULLTERM field. */
        const unsigned char full[4] = {'a', 'b', 'c', 'd'};
        write_scalar_fixed_string(file, "fixed_full_no_terminator", 4, H5T_STR_NULLTERM,
                                  H5T_CSET_ASCII, full);
    }
    {
        unsigned char long_text[200];
        memset(long_text, 'A', sizeof(long_text));
        long_text[0] = 'S';
        long_text[199] = 'E';
        write_scalar_fixed_string(file, "fixed_long_200", sizeof(long_text), H5T_STR_NULLPAD,
                                  H5T_CSET_ASCII, long_text);
    }

    /* Variable-length strings. */
    write_vlen_string_scalar(file, "vlen_scalar", "可变长度字符串 hello");
    {
        const char *values[3] = {"", "short", "中文 UTF-8"};
        write_vlen_string_array(file, "vlen_array", values, 3);
    }
    {
        char long_vlen[2001];
        for (int i = 0; i < 2000; ++i) long_vlen[i] = (i % 80 == 79) ? '\n' : (char)('a' + (i % 26));
        long_vlen[2000] = '\0';
        write_vlen_string_scalar(file, "vlen_long_2000", long_vlen);
    }
    write_vlen_string_scalar(file, "json_scalar", "{\"name\":\"样本\",\"value\":1.5,\"flags\":[true,null,1234567890123456789]}");

    /* Fixed-length string array. */
    {
        unsigned char rows[3 * 8];
        memset(rows, 0, sizeof(rows));
        rows[0 * 8 + 0] = 'a';
        rows[0 * 8 + 1] = 'b';
        rows[1 * 8 + 0] = 'c';
        rows[2 * 8 + 0] = 'd';
        write_fixed_string_array(file, "fixed_string_array", 8, H5T_CSET_ASCII, 3, rows);
    }

    /* Attributes. */
    {
        const unsigned char attr_fixed[8] = {'a', 't', 't', 'r', 0, 0, 0, 0};
        add_string_attr(file, "fixed_attr", 8, H5T_STR_NULLPAD, H5T_CSET_ASCII, attr_fixed);
        add_vlen_attr(file, "vlen_attr", "可变属性文本");
    }
    {
        hid_t dset = H5Dopen2(file, "/fixed_nullpad", H5P_DEFAULT);
        if (dset < 0) fail("open fixed_nullpad");
        const unsigned char note[12] = {'n', 'o', 't', 'e', ' ', 'p', 'a', 'd', ' ', ' ', ' ', ' '};
        add_string_attr(dset, "note", 12, H5T_STR_SPACEPAD, H5T_CSET_ASCII, note);
        H5Dclose(dset);
    }

    /* Opaque datatype. */
    {
        hid_t type = H5Tcreate(H5T_OPAQUE, 4);
        if (type < 0) fail("H5Tcreate opaque");
        if (H5Tset_tag(type, "test_opaque") < 0) fail("H5Tset_tag");
        hsize_t dims[1] = {2};
        hid_t space = H5Screate_simple(1, dims, NULL);
        hid_t dset = H5Dcreate2(file, "opaque_ds", type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        if (dset < 0) fail("H5Dcreate2 opaque");
        unsigned char raw[8] = {0x01, 0x02, 0x03, 0x04, 0xAA, 0xBB, 0xCC, 0xDD};
        if (H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, raw) < 0) fail("H5Dwrite opaque");
        H5Dclose(dset);
        H5Sclose(space);
        H5Tclose(type);
    }

    /* Bitfield datatype. */
    {
        hid_t type = H5Tcopy(H5T_STD_B16LE);
        if (type < 0) fail("H5Tcopy bitfield");
        hsize_t dims[1] = {2};
        hid_t space = H5Screate_simple(1, dims, NULL);
        hid_t dset = H5Dcreate2(file, "bitfield_ds", type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        if (dset < 0) fail("H5Dcreate2 bitfield");
        unsigned char raw[4] = {0x34, 0x12, 0xCD, 0xAB};
        if (H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, raw) < 0) fail("H5Dwrite bitfield");
        H5Dclose(dset);
        H5Sclose(space);
        H5Tclose(type);
    }

    /* External raw storage (raw file is created next to the sample). */
    {
        hid_t space = H5Screate_simple(1, (hsize_t[]){4}, NULL);
        hid_t dcpl = H5Pcreate(H5P_DATASET_CREATE);
        if (dcpl < 0) fail("H5Pcreate dcpl");
        if (H5Pset_external(dcpl, "raw_external.bin", 0, 16) < 0) fail("H5Pset_external");
        hid_t dset = H5Dcreate2(file, "external_raw", H5T_STD_I32LE, space, H5P_DEFAULT, dcpl, H5P_DEFAULT);
        if (dset < 0) fail("H5Dcreate2 external");
        int values[4] = {10, 20, 30, 40};
        if (H5Dwrite(dset, H5T_NATIVE_INT, H5S_ALL, H5S_ALL, H5P_DEFAULT, values) < 0)
            fail("H5Dwrite external");
        H5Dclose(dset);
        H5Pclose(dcpl);
        H5Sclose(space);
    }

    /* Links. */
    if (H5Lcreate_hard(file, "/fixed_nullpad", file, "/hard_alias", H5P_DEFAULT, H5P_DEFAULT) < 0)
        fail("H5Lcreate_hard alias");
    if (H5Lcreate_soft("/fixed_nullpad", file, "/soft_to_fixed", H5P_DEFAULT, H5P_DEFAULT) < 0)
        fail("H5Lcreate_soft valid");
    if (H5Lcreate_soft("/does/not/exist", file, "/soft_dangling", H5P_DEFAULT, H5P_DEFAULT) < 0)
        fail("H5Lcreate_soft dangling");
    if (H5Lcreate_soft("/soft_cycle_b", file, "/soft_cycle_a", H5P_DEFAULT, H5P_DEFAULT) < 0)
        fail("H5Lcreate_soft cycle a");
    if (H5Lcreate_soft("/soft_cycle_a", file, "/soft_cycle_b", H5P_DEFAULT, H5P_DEFAULT) < 0)
        fail("H5Lcreate_soft cycle b");
    if (H5Lcreate_external("other_file.h5", "/target", file, "/ext_link", H5P_DEFAULT, H5P_DEFAULT) < 0)
        fail("H5Lcreate_external");
    if (H5Lcreate_soft("/ext_link", file, "/soft_to_ext", H5P_DEFAULT, H5P_DEFAULT) < 0)
        fail("H5Lcreate_soft to ext");

    /* Group cycles: /loop/self -> /loop, /loop/sub/back -> /loop. */
    {
        hid_t g = H5Gcreate2(file, "/loop", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        if (g < 0) fail("create loop");
        hid_t sub = H5Gcreate2(g, "sub", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        if (sub < 0) fail("create loop/sub");
        hid_t scalar_space = H5Screate(H5S_SCALAR);
        hid_t dset = H5Dcreate2(sub, "value", H5T_STD_I32LE, scalar_space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        if (dset < 0) fail("create loop/sub/value");
        int v = 7;
        if (H5Dwrite(dset, H5T_NATIVE_INT, H5S_ALL, H5S_ALL, H5P_DEFAULT, &v) < 0)
            fail("write loop/sub/value");
        H5Dclose(dset);
        H5Sclose(scalar_space);
        if (H5Lcreate_hard(file, "/loop", file, "/loop/self", H5P_DEFAULT, H5P_DEFAULT) < 0)
            fail("hard cycle self");
        if (H5Lcreate_hard(file, "/loop", file, "/loop/sub/back", H5P_DEFAULT, H5P_DEFAULT) < 0)
            fail("hard cycle back");
        H5Gclose(sub);
        H5Gclose(g);
    }

    /* Soft link to a group containing a cycle back to an ancestor. */
    {
        hid_t g = H5Gcreate2(file, "/alt", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        if (g < 0) fail("create alt");
        H5Gclose(g);
        if (H5Lcreate_soft("/loop", file, "/alt/linked_loop", H5P_DEFAULT, H5P_DEFAULT) < 0)
            fail("soft linked_loop");
    }

    H5Fclose(file);
    free(dir);
    return 0;
}
