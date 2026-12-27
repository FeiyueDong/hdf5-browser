/*
 * Generates the small H04-4 Compound verification sample
 * (tests/samples/compounds.h5). Uses the HDF5 C API directly so file member
 * offsets, padding, definition order, endianness, Enum bases and fixed-string
 * padding/character-set metadata can be controlled exactly.
 *
 * Build: cc -std=c11 -O2 scripts/gen_compound_samples.c -lhdf5 -o /tmp/gen_compound
 * Usage: /tmp/gen_compound tests/samples/compounds.h5
 */
#include <hdf5.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void fail(const char *what) {
    fprintf(stderr, "gen_compound_samples: %s failed\n", what);
    exit(1);
}

static void check(hid_t id, const char *what) {
    if (id < 0) fail(what);
}

static void put_uint(unsigned char *dst, size_t offset, uint64_t value, size_t size, int big) {
    for (size_t i = 0; i < size; ++i) {
        const unsigned char byte = (unsigned char)((value >> (8 * i)) & 0xFFu);
        if (big)
            dst[offset + size - 1 - i] = byte;
        else
            dst[offset + i] = byte;
    }
}

static void put_i64(unsigned char *dst, size_t offset, int64_t value, size_t size, int big) {
    uint64_t raw = (uint64_t)value;
    if (size < 8) {
        raw &= ((uint64_t)1 << (size * 8)) - 1;
    }
    put_uint(dst, offset, raw, size, big);
}

static void put_f32(unsigned char *dst, size_t offset, float value, int big) {
    uint32_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    put_uint(dst, offset, bits, 4, big);
}

static void put_f64(unsigned char *dst, size_t offset, double value, int big) {
    uint64_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    put_uint(dst, offset, bits, 8, big);
}

static void put_fixed_string(unsigned char *dst, size_t offset, size_t size, const char *text,
                             H5T_str_t pad) {
    memset(dst + offset, pad == H5T_STR_SPACEPAD ? ' ' : 0, size);
    const size_t len = strlen(text);
    memcpy(dst + offset, text, len < size ? len : size);
}

static hid_t make_fixed_string(size_t size, H5T_str_t pad, H5T_cset_t cset) {
    hid_t type = H5Tcopy(H5T_C_S1);
    check(type, "H5Tcopy C_S1");
    check(H5Tset_size(type, size), "H5Tset_size string");
    check(H5Tset_strpad(type, pad), "H5Tset_strpad");
    check(H5Tset_cset(type, cset), "H5Tset_cset");
    return type;
}

static hid_t make_int_type(size_t size, int is_signed, int big) {
    hid_t base = -1;
    if (is_signed) {
        base = H5Tcopy(size == 1 ? H5T_STD_I8LE
                       : size == 2 ? H5T_STD_I16LE
                       : size == 4 ? H5T_STD_I32LE
                                   : H5T_STD_I64LE);
    } else {
        base = H5Tcopy(size == 1 ? H5T_STD_U8LE
                       : size == 2 ? H5T_STD_U16LE
                       : size == 4 ? H5T_STD_U32LE
                                   : H5T_STD_U64LE);
    }
    check(base, "H5Tcopy integer");
    check(H5Tset_order(base, big ? H5T_ORDER_BE : H5T_ORDER_LE), "H5Tset_order integer");
    return base;
}

static hid_t make_enum_type(hid_t base, int big, const char *const *names,
                            const uint64_t *values, size_t count) {
    const size_t size = (size_t)H5Tget_size(base);
    if (size == 0 || size > 8) fail("unexpected enum size");
    hid_t type = H5Tenum_create(base);
    check(type, "H5Tenum_create");
    for (size_t i = 0; i < count; ++i) {
        unsigned char raw[8] = {0};
        put_uint(raw, 0, values[i], size, big);
        check(H5Tenum_insert(type, names[i], raw), "H5Tenum_insert");
    }
    return type;
}

static hid_t make_ref_type(void) {
#ifdef H5T_STD_REF_OBJ
    return H5Tcopy(H5T_STD_REF_OBJ);
#else
    return H5Tcopy(H5T_STD_REF);
#endif
}

static void write_dataset_raw(hid_t file, const char *name, hid_t type, int rank,
                              const hsize_t *dims, const void *buffer) {
    hid_t space = rank == 0 ? H5Screate(H5S_SCALAR)
                            : H5Screate_simple(rank, dims, NULL);
    check(space, "H5Screate dataset");
    hid_t dset = H5Dcreate2(file, name, type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    check(dset, "H5Dcreate2 dataset");
    if (buffer) {
        check(H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, buffer), "H5Dwrite dataset");
    }
    H5Dclose(dset);
    H5Sclose(space);
}

static void add_attr_raw(hid_t object, const char *name, hid_t type, int rank,
                         const hsize_t *dims, const void *buffer) {
    hid_t space = rank == 0 ? H5Screate(H5S_SCALAR)
                            : H5Screate_simple(rank, dims, NULL);
    check(space, "H5Screate attr");
    hid_t attr = H5Acreate2(object, name, type, space, H5P_DEFAULT, H5P_DEFAULT);
    check(attr, "H5Acreate2 attr");
    if (buffer) {
        check(H5Awrite(attr, type, buffer), "H5Awrite attr");
    }
    H5Aclose(attr);
    H5Sclose(space);
}

static hid_t add_member(hid_t compound, const char *name, size_t offset, hid_t member_type) {
    check(H5Tinsert(compound, name, offset, member_type), "H5Tinsert");
    return member_type;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s output.h5\n", argv[0]);
        return 2;
    }
    hid_t file = H5Fcreate(argv[1], H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
    check(file, "H5Fcreate");

    /* Shared Enum and fixed-string types. */
    hid_t enum_i32_base = make_int_type(4, 1, 0);
    const char *status_names[] = {"Normal", "Warning", "Critical", "Neg"};
    const uint64_t status_values[] = {0, 1, 2, (uint64_t)(int64_t)-7};
    hid_t enum_i32 =
        make_enum_type(enum_i32_base, 0, status_names, status_values, 4);

    hid_t enum_u64_base = make_int_type(8, 0, 0);
    const char *big_names[] = {"Zero", "Above53", "One63", "Big", "Max"};
    const uint64_t big_values[] = {0, 9007199254740993ULL, 9223372036854775808ULL,
                                   18446744073709551614ULL, 18446744073709551615ULL};
    hid_t enum_u64 = make_enum_type(enum_u64_base, 0, big_names, big_values, 5);

    hid_t enum_i32_be_base = make_int_type(4, 1, 1);
    const char *be_i32_names[] = {"Normal", "Critical", "Neg"};
    const uint64_t be_i32_values[] = {0, 2, (uint64_t)(int64_t)-7};
    hid_t enum_i32_be =
        make_enum_type(enum_i32_be_base, 1, be_i32_names, be_i32_values, 3);

    hid_t enum_u64_be_base = make_int_type(8, 0, 1);
    hid_t enum_u64_be =
        make_enum_type(enum_u64_be_base, 1, big_names, big_values, 5);

    hid_t str_ascii_nullterm = make_fixed_string(8, H5T_STR_NULLTERM, H5T_CSET_ASCII);
    hid_t str_ascii_nullpad = make_fixed_string(8, H5T_STR_NULLPAD, H5T_CSET_ASCII);
    hid_t str_utf8_nullpad = make_fixed_string(24, H5T_STR_NULLPAD, H5T_CSET_UTF8);
    hid_t str_ascii_spacepad = make_fixed_string(8, H5T_STR_SPACEPAD, H5T_CSET_ASCII);

    /* Root scalar/rank1/rank2 Compound attributes. */
    hid_t str_utf8_12 = make_fixed_string(12, H5T_STR_NULLPAD, H5T_CSET_UTF8);
    {
        const size_t size = 32;
        hid_t type = H5Tcreate(H5T_COMPOUND, size);
        check(type, "H5Tcreate root attr scalar");
        add_member(type, "id", 0, H5T_STD_I32LE);
        add_member(type, "ratio", 8, H5T_IEEE_F64LE);
        add_member(type, "state", 16, enum_i32);
        add_member(type, "label", 20, str_utf8_12);
        unsigned char rec[32] = {0};
        put_i64(rec, 0, 42, 4, 0);
        put_f64(rec, 8, 2.5, 0);
        put_i64(rec, 16, 2, 4, 0);
        put_fixed_string(rec, 20, 12, "root", H5T_STR_NULLPAD);
        add_attr_raw(file, "attr_scalar_compound", type, 0, NULL, rec);
        H5Tclose(type);
    }
    {
        const size_t size = 28;
        hid_t type = H5Tcreate(H5T_COMPOUND, size);
        check(type, "H5Tcreate root attr rank1");
        add_member(type, "id", 0, H5T_STD_I16LE);
        add_member(type, "score", 4, H5T_IEEE_F32LE);
        add_member(type, "state", 8, enum_i32);
        add_member(type, "tag", 12, str_ascii_nullterm);
        unsigned char recs[3][28];
        memset(recs, 0, sizeof(recs));
        put_i64(recs[0], 0, 1, 2, 0);
        put_f32(recs[0], 4, 1.5f, 0);
        put_i64(recs[0], 8, 0, 4, 0);
        put_fixed_string(recs[0], 12, 8, "A", H5T_STR_NULLTERM);
        put_i64(recs[1], 0, 2, 2, 0);
        put_f32(recs[1], 4, -2.25f, 0);
        put_i64(recs[1], 8, 7, 4, 0);
        put_fixed_string(recs[1], 12, 8, "B", H5T_STR_NULLTERM);
        put_i64(recs[2], 0, 3, 2, 0);
        put_f32(recs[2], 4, 0.0f, 0);
        put_i64(recs[2], 8, 2, 4, 0);
        put_fixed_string(recs[2], 12, 8, "C", H5T_STR_NULLTERM);
        const hsize_t dims[1] = {3};
        add_attr_raw(file, "attr_rank1_compound", type, 1, dims, recs);
        const hsize_t dims2[2] = {2, 3};
        unsigned char recs2[6][28];
        for (int i = 0; i < 6; ++i) memcpy(recs2[i], recs[i % 3], 28);
        add_attr_raw(file, "attr_rank2_compound", type, 2, dims2, recs2);
        H5Tclose(type);
    }

    /* Scalar single-member and mixed Datasets. */
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 4);
        add_member(type, "only_int", 0, H5T_STD_I32LE);
        unsigned char rec[4];
        put_i64(rec, 0, -12345, 4, 0);
        write_dataset_raw(file, "scalar_single_int", type, 0, NULL, rec);
        H5Tclose(type);
    }
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 8);
        add_member(type, "only_float", 0, H5T_IEEE_F64LE);
        unsigned char rec[8];
        put_f64(rec, 0, -0.5, 0);
        write_dataset_raw(file, "scalar_single_float", type, 0, NULL, rec);
        H5Tclose(type);
    }
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 8);
        add_member(type, "id", 0, H5T_STD_I32LE);
        add_member(type, "value", 4, H5T_IEEE_F32LE);
        unsigned char rec[8];
        put_i64(rec, 0, 7, 4, 0);
        put_f32(rec, 4, 2.5f, 0);
        write_dataset_raw(file, "scalar_basic", type, 0, NULL, rec);
        H5Tclose(type);
    }

    /* Rank 1 basic numeric widths/signs and special values. */
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 48);
        add_member(type, "i8", 0, H5T_STD_I8LE);
        add_member(type, "u8", 1, H5T_STD_U8LE);
        add_member(type, "i16", 2, H5T_STD_I16LE);
        add_member(type, "u16", 4, H5T_STD_U16LE);
        add_member(type, "i32", 8, H5T_STD_I32LE);
        add_member(type, "u32", 12, H5T_STD_U32LE);
        add_member(type, "i64", 16, H5T_STD_I64LE);
        add_member(type, "u64", 24, H5T_STD_U64LE);
        add_member(type, "f32", 32, H5T_IEEE_F32LE);
        add_member(type, "f64", 40, H5T_IEEE_F64LE);
        unsigned char recs[4][48];
        memset(recs, 0, sizeof(recs));
        /* Record 0: min/max boundaries. */
        put_i64(recs[0], 0, -128, 1, 0);
        put_uint(recs[0], 1, 255, 1, 0);
        put_i64(recs[0], 2, -32768, 2, 0);
        put_uint(recs[0], 4, 65535, 2, 0);
        put_i64(recs[0], 8, -2147483648LL, 4, 0);
        put_uint(recs[0], 12, 4294967295ULL, 4, 0);
        put_i64(recs[0], 16, INT64_MIN, 8, 0);
        put_uint(recs[0], 24, UINT64_MAX, 8, 0);
        put_f32(recs[0], 32, 1.5f, 0);
        put_f64(recs[0], 40, 0.1, 0);
        /* Record 1: negative and +Inf. */
        put_i64(recs[1], 0, -1, 1, 0);
        put_uint(recs[1], 1, 1, 1, 0);
        put_i64(recs[1], 2, -2, 2, 0);
        put_uint(recs[1], 4, 3, 2, 0);
        put_i64(recs[1], 8, -7, 4, 0);
        put_uint(recs[1], 12, 8, 4, 0);
        put_i64(recs[1], 16, -9007199254740993LL, 8, 0);
        put_uint(recs[1], 24, 9007199254740993ULL, 8, 0);
        put_f32(recs[1], 32, -2.5f, 0);
        put_f64(recs[1], 40, INFINITY, 0);
        /* Record 2: max, NaN, -0. */
        put_i64(recs[2], 0, 127, 1, 0);
        put_uint(recs[2], 1, 0, 1, 0);
        put_i64(recs[2], 2, 32767, 2, 0);
        put_uint(recs[2], 4, 0, 2, 0);
        put_i64(recs[2], 8, 2147483647LL, 4, 0);
        put_uint(recs[2], 12, 0, 4, 0);
        put_i64(recs[2], 16, INT64_MAX, 8, 0);
        put_uint(recs[2], 24, 9223372036854775813ULL, 8, 0);
        put_f32(recs[2], 32, NAN, 0);
        put_f64(recs[2], 40, NAN, 0);
        /* Record 3: fractional values and -Inf. */
        put_i64(recs[3], 0, 5, 1, 0);
        put_uint(recs[3], 1, 6, 1, 0);
        put_i64(recs[3], 2, 7, 2, 0);
        put_uint(recs[3], 4, 8, 2, 0);
        put_i64(recs[3], 8, 9, 4, 0);
        put_uint(recs[3], 12, 10, 4, 0);
        put_i64(recs[3], 16, 11, 8, 0);
        put_uint(recs[3], 24, 12, 8, 0);
        put_f32(recs[3], 32, 6.25f, 0);
        put_f64(recs[3], 40, -123.456789012345, 0);
        const hsize_t dims[1] = {4};
        write_dataset_raw(file, "rank1_basic", type, 1, dims, recs);
        H5Tclose(type);
    }

    /* Rank 1 mixed numeric + Enum + fixed strings with different padding/csets. */
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 56);
        add_member(type, "id", 0, H5T_STD_I32LE);
        add_member(type, "status", 4, enum_i32);
        add_member(type, "big", 8, enum_u64);
        add_member(type, "label_ascii", 16, str_ascii_nullterm);
        add_member(type, "label_utf8", 24, str_utf8_nullpad);
        add_member(type, "pad_text", 48, str_ascii_spacepad);
        unsigned char recs[4][56];
        memset(recs, 0, sizeof(recs));
        put_i64(recs[0], 0, 1, 4, 0);
        put_i64(recs[0], 4, 0, 4, 0);
        put_uint(recs[0], 8, 9007199254740993ULL, 8, 0);
        put_fixed_string(recs[0], 16, 8, "alpha", H5T_STR_NULLTERM);
        put_fixed_string(recs[0], 24, 24, "中文 UTF-8", H5T_STR_NULLPAD);
        put_fixed_string(recs[0], 48, 8, "pad", H5T_STR_SPACEPAD);

        put_i64(recs[1], 0, -2, 4, 0);
        put_i64(recs[1], 4, 7, 4, 0); /* undefined */
        put_uint(recs[1], 8, UINT64_MAX, 8, 0);
        put_fixed_string(recs[1], 16, 8, "beta", H5T_STR_NULLTERM);
        put_fixed_string(recs[1], 24, 24, "a\tb\n\"q\"\\z 中", H5T_STR_NULLPAD);
        put_fixed_string(recs[1], 48, 8, "s", H5T_STR_SPACEPAD);

        put_i64(recs[2], 0, 3, 4, 0);
        put_i64(recs[2], 4, -7, 4, 0);
        put_uint(recs[2], 8, 18446744073709551613ULL, 8, 0); /* undefined */
        put_fixed_string(recs[2], 16, 8, "", H5T_STR_NULLTERM);
        put_fixed_string(recs[2], 24, 24, "line1\nline2", H5T_STR_NULLPAD);
        put_fixed_string(recs[2], 48, 8, "x y", H5T_STR_SPACEPAD);

        put_i64(recs[3], 0, 4, 4, 0);
        put_i64(recs[3], 4, 2, 4, 0);
        put_uint(recs[3], 8, 0, 8, 0);
        put_fixed_string(recs[3], 16, 8, "abcdefg", H5T_STR_NULLTERM);
        put_fixed_string(recs[3], 24, 24, "", H5T_STR_NULLPAD);
        put_fixed_string(recs[3], 48, 8, "", H5T_STR_SPACEPAD);
        const hsize_t dims[1] = {4};
        write_dataset_raw(file, "rank1_mixed", type, 1, dims, recs);
        H5Tclose(type);
    }

    /* Non-contiguous/padded layout; definition order differs from offset order. */
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 48);
        add_member(type, "late", 32, H5T_STD_I16LE);
        add_member(type, "early", 0, H5T_STD_I32LE);
        add_member(type, "mid", 16, H5T_IEEE_F64LE);
        add_member(type, "flag", 40, H5T_STD_U8LE);
        add_member(type, "label", 4, str_ascii_nullpad);
        unsigned char recs[3][48];
        memset(recs, 0, sizeof(recs));
        put_i64(recs[0], 32, -2, 2, 0);
        put_i64(recs[0], 0, 100, 4, 0);
        put_f64(recs[0], 16, 1.5, 0);
        put_uint(recs[0], 40, 1, 1, 0);
        put_fixed_string(recs[0], 4, 8, "abc", H5T_STR_NULLPAD);

        put_i64(recs[1], 32, 300, 2, 0);
        put_i64(recs[1], 0, -200, 4, 0);
        put_f64(recs[1], 16, -3.25, 0);
        put_uint(recs[1], 40, 0, 1, 0);
        put_fixed_string(recs[1], 4, 8, "xy", H5T_STR_NULLPAD);

        put_i64(recs[2], 32, -4, 2, 0);
        put_i64(recs[2], 0, 300, 4, 0);
        put_f64(recs[2], 16, 0.0, 0);
        put_uint(recs[2], 40, 255, 1, 0);
        put_fixed_string(recs[2], 4, 8, "z", H5T_STR_NULLPAD);
        const hsize_t dims[1] = {3};
        write_dataset_raw(file, "rank1_layout", type, 1, dims, recs);
        H5Tclose(type);
    }

    /* Big-endian numeric and Enum members. */
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 40);
        hid_t i32_be = make_int_type(4, 1, 1);
        hid_t u64_be = make_int_type(8, 0, 1);
        add_member(type, "i32_be", 0, i32_be);
        add_member(type, "u64_be", 4, u64_be);
        add_member(type, "f32_be", 12, H5T_IEEE_F32BE);
        add_member(type, "f64_be", 16, H5T_IEEE_F64BE);
        add_member(type, "status_i32_be", 24, enum_i32_be);
        add_member(type, "status_u64_be", 28, enum_u64_be);
        unsigned char recs[4][40];
        memset(recs, 0, sizeof(recs));
        put_i64(recs[0], 0, -123, 4, 1);
        put_uint(recs[0], 4, 9007199254740993ULL, 8, 1);
        put_f32(recs[0], 12, 1.25f, 1);
        put_f64(recs[0], 16, 0.1, 1);
        put_i64(recs[0], 24, 2, 4, 1);
        put_uint(recs[0], 28, UINT64_MAX, 8, 1);

        put_i64(recs[1], 0, 2147483647LL, 4, 1);
        put_uint(recs[1], 4, UINT64_MAX, 8, 1);
        put_f32(recs[1], 12, NAN, 1);
        put_f64(recs[1], 16, INFINITY, 1);
        put_i64(recs[1], 24, 7, 4, 1); /* undefined */
        put_uint(recs[1], 28, 18446744073709551613ULL, 8, 1); /* undefined */

        put_i64(recs[2], 0, -2147483648LL, 4, 1);
        put_uint(recs[2], 4, 0, 8, 1);
        put_f32(recs[2], 12, -0.0f, 1);
        put_f64(recs[2], 16, -INFINITY, 1);
        put_i64(recs[2], 24, -7, 4, 1);
        put_uint(recs[2], 28, 9007199254740993ULL, 8, 1);

        put_i64(recs[3], 0, 0, 4, 1);
        put_uint(recs[3], 4, 18446744073709551614ULL, 8, 1);
        put_f32(recs[3], 12, -2.5f, 1);
        put_f64(recs[3], 16, -0.0, 1);
        put_i64(recs[3], 24, -1, 4, 1); /* undefined negative */
        put_uint(recs[3], 28, 0, 8, 1);
        const hsize_t dims[1] = {4};
        write_dataset_raw(file, "rank1_endian", type, 1, dims, recs);
        H5Tclose(type);
        H5Tclose(i32_be);
        H5Tclose(u64_be);
    }

    /* Rank 2 metadata-only dataset. */
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 24);
        add_member(type, "id", 0, H5T_STD_I32LE);
        add_member(type, "value", 8, H5T_IEEE_F64LE);
        add_member(type, "status", 16, enum_i32);
        unsigned char recs[6][24];
        memset(recs, 0, sizeof(recs));
        for (int i = 0; i < 6; ++i) {
            put_i64(recs[i], 0, i, 4, 0);
            put_f64(recs[i], 8, i * 0.5, 0);
            put_i64(recs[i], 16, i % 3, 4, 0);
        }
        const hsize_t dims[2] = {2, 3};
        write_dataset_raw(file, "rank2_metadata", type, 2, dims, recs);
        H5Tclose(type);
    }

    /* Pagination / large-record sample: 2501 records. */
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 20);
        add_member(type, "id", 0, H5T_STD_I32LE);
        add_member(type, "score", 8, H5T_IEEE_F64LE);
        add_member(type, "status", 16, enum_i32);
        const size_t count = 2501;
        unsigned char *recs = (unsigned char *)calloc(count, 20);
        if (!recs) fail("calloc paged_records");
        const uint64_t status_cycle[] = {0, 1, 2, 7, (uint64_t)(int64_t)-7};
        for (size_t i = 0; i < count; ++i) {
            unsigned char *rec = recs + i * 20;
            put_i64(rec, 0, (int64_t)i, 4, 0);
            put_f64(rec, 8, (double)i * 0.25, 0);
            put_uint(rec, 16, status_cycle[i % 5], 4, 0);
        }
        const hsize_t dims[1] = {(hsize_t)count};
        write_dataset_raw(file, "paged_records", type, 1, dims, recs);
        free(recs);
        H5Tclose(type);
    }

    /* Many members for field-set / budget tests. */
    {
        const int members = 64;
        hid_t type = H5Tcreate(H5T_COMPOUND, (size_t)members * 4);
        for (int i = 0; i < members; ++i) {
            char name[16];
            snprintf(name, sizeof(name), "m%03d", i);
            check(H5Tinsert(type, name, (size_t)i * 4, H5T_STD_I32LE), "H5Tinsert many");
        }
        unsigned char recs[2][256];
        memset(recs, 0, sizeof(recs));
        for (int i = 0; i < members; ++i) {
            put_i64(recs[0], (size_t)i * 4, i, 4, 0);
            put_i64(recs[1], (size_t)i * 4, 1000 + i, 4, 0);
        }
        const hsize_t dims[1] = {2};
        write_dataset_raw(file, "many_members", type, 1, dims, recs);
        H5Tclose(type);
    }

    /* Unsupported fixed-layout members mixed with supported members. */
    hid_t unsupported_fixed_type = -1;
    {
        hid_t nested = H5Tcreate(H5T_COMPOUND, 8);
        add_member(nested, "x", 0, H5T_IEEE_F32LE);
        add_member(nested, "y", 4, H5T_IEEE_F32LE);
        const hsize_t arr_dims[1] = {3};
        hid_t array_type = H5Tarray_create2(H5T_IEEE_F32LE, 1, arr_dims);
        check(array_type, "H5Tarray_create2");
        hid_t opaque = H5Tcreate(H5T_OPAQUE, 4);
        check(opaque, "H5Tcreate opaque");
        check(H5Tset_tag(opaque, "raw4"), "H5Tset_tag");
        hid_t bits = H5Tcopy(H5T_STD_B8LE);
        check(bits, "H5Tcopy bitfield");
        hid_t odd_int = make_int_type(2, 1, 0);
        check(H5Tset_precision(odd_int, 12), "odd_int precision");
        hid_t odd_enum_base = make_int_type(2, 1, 0);
        check(H5Tset_precision(odd_enum_base, 12), "odd_enum precision");
        const char *odd_names[] = {"Five", "Nine"};
        const uint64_t odd_values[] = {5, 9};
        hid_t odd_enum = make_enum_type(odd_enum_base, 0, odd_names, odd_values, 2);

        hid_t type = H5Tcreate(H5T_COMPOUND, 48);
        add_member(type, "id", 0, H5T_STD_I32LE);
        add_member(type, "label", 4, str_ascii_nullpad);
        add_member(type, "status", 12, enum_i32);
        add_member(type, "position", 16, nested);
        add_member(type, "accel", 24, array_type);
        add_member(type, "opaque_payload", 36, opaque);
        add_member(type, "bits", 40, bits);
        add_member(type, "odd_int", 42, odd_int);
        add_member(type, "odd_enum", 44, odd_enum);
        unsigned char recs[3][48];
        memset(recs, 0, sizeof(recs));
        for (int i = 0; i < 3; ++i) {
            put_i64(recs[i], 0, 10 + i, 4, 0);
            char label[16];
            snprintf(label, sizeof(label), "row%d", i);
            put_fixed_string(recs[i], 4, 8, label, H5T_STR_NULLPAD);
            put_i64(recs[i], 12, i % 3, 4, 0);
            put_f32(recs[i], 16, (float)i, 0);
            put_f32(recs[i], 20, (float)i + 0.5f, 0);
            put_f32(recs[i], 24, 1.0f, 0);
            put_f32(recs[i], 28, 2.0f, 0);
            put_f32(recs[i], 32, 3.0f, 0);
            put_uint(recs[i], 36, 0xA1B2C3D4ULL, 4, 0);
            put_uint(recs[i], 40, 0x5A, 1, 0);
            put_i64(recs[i], 42, i, 2, 0);
            put_i64(recs[i], 44, i % 2 ? 9 : 5, 2, 0);
        }
        const hsize_t dims[1] = {3};
        write_dataset_raw(file, "unsupported_mixed", type, 1, dims, recs);
        unsupported_fixed_type = type;
        H5Tclose(nested);
        H5Tclose(array_type);
        H5Tclose(opaque);
        H5Tclose(bits);
        H5Tclose(odd_int);
        H5Tclose(odd_enum);
        H5Tclose(odd_enum_base);
    }

    /* Unsupported variable-length / reference members mixed with supported ones. */
    {
        hid_t vlen_type = H5Tvlen_create(H5T_STD_I32LE);
        check(vlen_type, "H5Tvlen_create");
        hid_t vstr_type = H5Tcopy(H5T_C_S1);
        check(vstr_type, "H5Tcopy vstr");
        check(H5Tset_size(vstr_type, H5T_VARIABLE), "H5Tset_size variable");
        check(H5Tset_cset(vstr_type, H5T_CSET_UTF8), "H5Tset_cset variable");
        hid_t ref_type = make_ref_type();
        check(ref_type, "H5Tcopy ref");

        const size_t vlen_sz = (size_t)H5Tget_size(vlen_type);
        const size_t vstr_sz = (size_t)H5Tget_size(vstr_type);
        const size_t ref_sz = (size_t)H5Tget_size(ref_type);
        const size_t off_vlen = 16;
        const size_t off_vstr = off_vlen + ((vlen_sz + 7) / 8) * 8;
        const size_t off_ref = off_vstr + ((vstr_sz + 7) / 8) * 8;
        const size_t record_size = off_ref + ((ref_sz + 7) / 8) * 8;

        hid_t type = H5Tcreate(H5T_COMPOUND, record_size);
        check(type, "H5Tcreate vlen compound");
        add_member(type, "id", 0, H5T_STD_I32LE);
        add_member(type, "label", 4, str_ascii_nullpad);
        add_member(type, "status", 12, enum_i32);
        add_member(type, "vlens", off_vlen, vlen_type);
        add_member(type, "vstring", off_vstr, vstr_type);
        add_member(type, "reference", off_ref, ref_type);

        unsigned char *recs = (unsigned char *)calloc(2, record_size);
        if (!recs) fail("calloc vlen compound");
        const char *empty = "";
        for (int i = 0; i < 2; ++i) {
            unsigned char *rec = recs + (size_t)i * record_size;
            put_i64(rec, 0, 20 + i, 4, 0);
            put_fixed_string(rec, 4, 8, i ? "v2" : "v1", H5T_STR_NULLPAD);
            put_i64(rec, 12, i, 4, 0);
            /* vlen {len=0, p=NULL}; vlen string pointer to an empty string. */
            put_uint(rec, off_vlen, 0, 8, 0);
            put_uint(rec, off_vlen + 8, 0, 8, 0);
            const char *ptr = empty;
            memcpy(rec + off_vstr, &ptr, sizeof(ptr));
            /* Null object reference bytes stay zero. */
        }
        const hsize_t dims[1] = {2};
        write_dataset_raw(file, "unsupported_vlen_ref", type, 1, dims, recs);
        free(recs);
        H5Tclose(type);
        H5Tclose(vlen_type);
        H5Tclose(vstr_type);
        H5Tclose(ref_type);
    }

    /* Groups / Dataset / Named Datatype attributes at different object kinds. */
    {
        hid_t group = H5Gcreate2(file, "group_attrs", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        check(group, "create group_attrs");
        hid_t small = H5Tcreate(H5T_COMPOUND, 16);
        add_member(small, "i64", 0, H5T_STD_I64LE);
        add_member(small, "u64", 8, H5T_STD_U64LE);
        unsigned char srec[16];
        put_i64(srec, 0, INT64_MIN, 8, 0);
        put_uint(srec, 8, UINT64_MAX, 8, 0);
        add_attr_raw(group, "grp_attr_scalar", small, 0, NULL, srec);
        unsigned char r1[2][16];
        memset(r1, 0, sizeof(r1));
        put_i64(r1[0], 0, -9007199254740993LL, 8, 0);
        put_uint(r1[0], 8, 9007199254740993ULL, 8, 0);
        put_i64(r1[1], 0, 0, 8, 0);
        put_uint(r1[1], 8, 1, 8, 0);
        const hsize_t d1[1] = {2};
        add_attr_raw(group, "grp_attr_rank1", small, 1, d1, r1);
        const hsize_t d2[2] = {2, 2};
        unsigned char r2[4][16];
        for (int i = 0; i < 4; ++i) memcpy(r2[i], r1[i % 2], 16);
        add_attr_raw(group, "grp_attr_rank2", small, 2, d2, r2);

        if (unsupported_fixed_type >= 0) {
            unsigned char mrec[48];
            memset(mrec, 0, sizeof(mrec));
            put_i64(mrec, 0, 99, 4, 0);
            put_fixed_string(mrec, 4, 8, "attr", H5T_STR_NULLPAD);
            put_i64(mrec, 12, 2, 4, 0);
            add_attr_raw(group, "grp_attr_unsupported", unsupported_fixed_type, 0, NULL,
                         mrec);
        }
        H5Tclose(small);

        hid_t sub = H5Gcreate2(group, "sub", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        check(sub, "create group_attrs/sub");
        hid_t sub_type = H5Tcreate(H5T_COMPOUND, 12);
        add_member(sub_type, "a", 0, H5T_STD_I32LE);
        add_member(sub_type, "b", 4, H5T_IEEE_F32LE);
        unsigned char subrec[12];
        put_i64(subrec, 0, -5, 4, 0);
        put_f32(subrec, 4, 4.5f, 0);
        add_attr_raw(sub, "sub_attr_scalar", sub_type, 0, NULL, subrec);
        H5Tclose(sub_type);
        H5Gclose(sub);
        H5Gclose(group);
    }
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 32);
        add_member(type, "code", 0, H5T_STD_I32LE);
        add_member(type, "temp", 4, H5T_IEEE_F64LE);
        add_member(type, "status", 12, enum_i32);
        add_member(type, "name", 16, str_utf8_12);
        /* Scalar annotated dataset. */
        unsigned char rec[32];
        memset(rec, 0, sizeof(rec));
        put_i64(rec, 0, 77, 4, 0);
        put_f64(rec, 4, 12.5, 0);
        put_i64(rec, 12, 1, 4, 0);
        put_fixed_string(rec, 16, 16, "sensor 温度", H5T_STR_NULLPAD);
        write_dataset_raw(file, "annotated_compound", type, 0, NULL, rec);

        hid_t small = H5Tcreate(H5T_COMPOUND, 12);
        add_member(small, "a", 0, H5T_STD_I32LE);
        add_member(small, "b", 4, H5T_IEEE_F32LE);
        unsigned char arec[12];
        put_i64(arec, 0, 5, 4, 0);
        put_f32(arec, 4, 1.5f, 0);
        hid_t dset = H5Dopen2(file, "annotated_compound", H5P_DEFAULT);
        check(dset, "open annotated_compound");
        add_attr_raw(dset, "ds_attr_scalar", small, 0, NULL, arec);
        unsigned char arr[3][12];
        for (int i = 0; i < 3; ++i) {
            put_i64(arr[i], 0, i + 1, 4, 0);
            put_f32(arr[i], 4, (float)i * 0.5f, 0);
        }
        const hsize_t d1[1] = {3};
        add_attr_raw(dset, "ds_attr_rank1", small, 1, d1, arr);
        const hsize_t d2[2] = {2, 2};
        unsigned char arr2[4][12];
        for (int i = 0; i < 4; ++i) memcpy(arr2[i], arr[i % 3], 12);
        add_attr_raw(dset, "ds_attr_rank2", small, 2, d2, arr2);
        if (unsupported_fixed_type >= 0) {
            unsigned char mrec[48];
            memset(mrec, 0, sizeof(mrec));
            put_i64(mrec, 0, 55, 4, 0);
            put_fixed_string(mrec, 4, 8, "dsattr", H5T_STR_NULLPAD);
            put_i64(mrec, 12, 0, 4, 0);
            add_attr_raw(dset, "ds_attr_unsupported", unsupported_fixed_type, 0, NULL,
                         mrec);
        }
        H5Dclose(dset);
        H5Tclose(small);
        H5Tclose(type);
    }
    {
        hid_t type = H5Tcreate(H5T_COMPOUND, 32);
        add_member(type, "code", 0, H5T_STD_I32LE);
        add_member(type, "temp", 4, H5T_IEEE_F64LE);
        add_member(type, "status", 12, enum_i32);
        add_member(type, "name", 16, str_utf8_12);
        check(H5Tcommit2(file, "named_compound_type", type, H5P_DEFAULT, H5P_DEFAULT,
                         H5P_DEFAULT),
              "H5Tcommit2 named_compound_type");
        hid_t small = H5Tcreate(H5T_COMPOUND, 8);
        add_member(small, "v", 0, H5T_STD_I32LE);
        add_member(small, "w", 4, H5T_STD_I32LE);
        unsigned char srec[8];
        put_i64(srec, 0, -8, 4, 0);
        put_i64(srec, 4, 9, 4, 0);
        add_attr_raw(type, "nt_attr_scalar", small, 0, NULL, srec);
        unsigned char arr[2][8];
        memcpy(arr[0], srec, 8);
        put_i64(arr[1], 0, 10, 4, 0);
        put_i64(arr[1], 4, 11, 4, 0);
        const hsize_t d1[1] = {2};
        add_attr_raw(type, "nt_attr_rank1", small, 1, d1, arr);
        const hsize_t d2[2] = {2, 2};
        unsigned char arr2[4][8];
        for (int i = 0; i < 4; ++i) memcpy(arr2[i], arr[i % 2], 8);
        add_attr_raw(type, "nt_attr_rank2", small, 2, d2, arr2);
        H5Tclose(small);
        H5Tclose(type);
    }

    if (unsupported_fixed_type >= 0) H5Tclose(unsupported_fixed_type);

    H5Tclose(str_ascii_nullterm);
    H5Tclose(str_ascii_nullpad);
    H5Tclose(str_utf8_nullpad);
    H5Tclose(str_utf8_12);
    H5Tclose(str_ascii_spacepad);
    H5Tclose(enum_u64_be);
    H5Tclose(enum_u64_be_base);
    H5Tclose(enum_i32_be);
    H5Tclose(enum_i32_be_base);
    H5Tclose(enum_u64);
    H5Tclose(enum_u64_base);
    H5Tclose(enum_i32);
    H5Tclose(enum_i32_base);
    H5Fclose(file);
    return 0;
}
