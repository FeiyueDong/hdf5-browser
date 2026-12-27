/*
 * Generates the small H04-5 Array verification sample (tests/samples/arrays.h5).
 * Uses the HDF5 C API directly so Array base types, dimensions, fixed-string
 * padding/character sets, endianness and unsupported base types are explicit.
 *
 * Build: cc -std=c11 -O2 scripts/gen_array_samples.c -lhdf5 -o /tmp/gen_array
 * Usage: /tmp/gen_array tests/samples/arrays.h5
 */
#include <hdf5.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void fail(const char *what) {
    fprintf(stderr, "gen_array_samples: %s failed\n", what);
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
    put_uint(dst, offset, (uint64_t)value, size, big);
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

static hid_t make_float_type(size_t size, int big) {
    hid_t base = H5Tcopy(size == 4 ? H5T_IEEE_F32LE : H5T_IEEE_F64LE);
    check(base, "H5Tcopy float");
    check(H5Tset_order(base, big ? H5T_ORDER_BE : H5T_ORDER_LE), "H5Tset_order float");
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

static void write_array_dataset(hid_t file, const char *name, hid_t base_type, int arr_rank,
                                const hsize_t *arr_dims, int space_rank,
                                const hsize_t *space_dims, const void *buffer) {
    hid_t array_type = H5Tarray_create2(base_type, arr_rank, arr_dims);
    check(array_type, "H5Tarray_create2 dataset");
    hid_t space = space_rank == 0 ? H5Screate(H5S_SCALAR)
                                  : H5Screate_simple(space_rank, space_dims, NULL);
    check(space, "H5Screate dataset");
    hid_t dset = H5Dcreate2(file, name, array_type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    check(dset, "H5Dcreate2 array dataset");
    if (buffer) check(H5Dwrite(dset, array_type, H5S_ALL, H5S_ALL, H5P_DEFAULT, buffer),
                      "H5Dwrite array dataset");
    H5Dclose(dset);
    H5Sclose(space);
    H5Tclose(array_type);
}

static void write_array_dataset_type(hid_t file, const char *name, hid_t array_type, int space_rank,
                                     const hsize_t *space_dims, const void *buffer) {
    hid_t space = space_rank == 0 ? H5Screate(H5S_SCALAR)
                                  : H5Screate_simple(space_rank, space_dims, NULL);
    check(space, "H5Screate typed dataset");
    hid_t dset = H5Dcreate2(file, name, array_type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    check(dset, "H5Dcreate2 typed array dataset");
    if (buffer) check(H5Dwrite(dset, array_type, H5S_ALL, H5S_ALL, H5P_DEFAULT, buffer),
                      "H5Dwrite typed array dataset");
    H5Dclose(dset);
    H5Sclose(space);
}

static void add_array_attr(hid_t object, const char *name, hid_t base_type, int arr_rank,
                           const hsize_t *arr_dims, int space_rank, const hsize_t *space_dims,
                           const void *buffer) {
    hid_t array_type = H5Tarray_create2(base_type, arr_rank, arr_dims);
    check(array_type, "H5Tarray_create2 attr");
    hid_t space = space_rank == 0 ? H5Screate(H5S_SCALAR)
                                  : H5Screate_simple(space_rank, space_dims, NULL);
    check(space, "H5Screate attr");
    hid_t attr = H5Acreate2(object, name, array_type, space, H5P_DEFAULT, H5P_DEFAULT);
    check(attr, "H5Acreate2 array attr");
    if (buffer) check(H5Awrite(attr, array_type, buffer), "H5Awrite array attr");
    H5Aclose(attr);
    H5Sclose(space);
    H5Tclose(array_type);
}

static void add_array_attr_type(hid_t object, const char *name, hid_t array_type, int space_rank,
                                const hsize_t *space_dims, const void *buffer) {
    hid_t space = space_rank == 0 ? H5Screate(H5S_SCALAR)
                                  : H5Screate_simple(space_rank, space_dims, NULL);
    check(space, "H5Screate typed attr");
    hid_t attr = H5Acreate2(object, name, array_type, space, H5P_DEFAULT, H5P_DEFAULT);
    check(attr, "H5Acreate2 typed array attr");
    if (buffer) check(H5Awrite(attr, array_type, buffer), "H5Awrite typed array attr");
    H5Aclose(attr);
    H5Sclose(space);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s output.h5\n", argv[0]);
        return 2;
    }
    hid_t file = H5Fcreate(argv[1], H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
    check(file, "H5Fcreate");

    hid_t i16_le = make_int_type(2, 1, 0);
    hid_t i32_le = make_int_type(4, 1, 0);
    hid_t i32_be = make_int_type(4, 1, 1);
    hid_t u64_le = make_int_type(8, 0, 0);
    hid_t f32_le = make_float_type(4, 0);
    hid_t f64_be = make_float_type(8, 1);

    const char *status_names[] = {"Normal", "Warning", "Critical", "Neg"};
    const uint64_t status_values[] = {0, 1, 2, (uint64_t)(int64_t)-7};
    hid_t enum_i32 = make_enum_type(i32_le, 0, status_names, status_values, 4);
    const char *big_names[] = {"Zero", "Above53", "Max"};
    const uint64_t big_values[] = {0, 9007199254740993ULL, 18446744073709551615ULL};
    hid_t u64_be = make_int_type(8, 0, 1);
    hid_t enum_u64_be = make_enum_type(u64_be, 1, big_names, big_values, 3);

    hid_t str_ascii_nullpad = make_fixed_string(12, H5T_STR_NULLPAD, H5T_CSET_ASCII);
    hid_t str_utf8_nullpad = make_fixed_string(16, H5T_STR_NULLPAD, H5T_CSET_UTF8);
    hid_t str_ascii_spacepad = make_fixed_string(8, H5T_STR_SPACEPAD, H5T_CSET_ASCII);

    /* Scalar Array Datasets. */
    {
        const hsize_t d3[1] = {3};
        unsigned char buf[3 * 4];
        put_f32(buf, 0, 1.5f, 0);
        put_f32(buf, 4, -2.25f, 0);
        put_f32(buf, 8, 3.75f, 0);
        write_array_dataset(file, "scalar_f32_3", f32_le, 1, d3, 0, NULL, buf);

        const hsize_t d2x3[2] = {2, 3};
        unsigned char grid[6 * 4];
        for (int i = 0; i < 6; ++i) put_i64(grid, (size_t)i * 4, i + 1, 4, 0);
        write_array_dataset(file, "scalar_i32_2x3", i32_le, 2, d2x3, 0, NULL, grid);

        unsigned char be[3 * 8];
        put_f64(be, 0, 0.1, 1);
        put_f64(be, 8, -2.5, 1);
        put_f64(be, 16, 1e300, 1);
        write_array_dataset(file, "scalar_f64_be_3", f64_be, 1, d3, 0, NULL, be);
    }

    /* Rank 1 Array Datasets. */
    {
        const hsize_t d2x3[2] = {2, 3};
        const hsize_t space4[1] = {4};
        unsigned char buf[4 * 6 * 4];
        for (int i = 0; i < 24; ++i) put_f32(buf, (size_t)i * 4, (float)i, 0);
        write_array_dataset(file, "rank1_f32_2x3", f32_le, 2, d2x3, 1, space4, buf);
    }
    {
        const hsize_t d3[1] = {3};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 3 * 8];
        put_f64(buf, 0, 1.25, 1);
        put_f64(buf, 8, -2.5, 1);
        put_f64(buf, 16, 3.75, 1);
        put_f64(buf, 24, 0.1, 1);
        put_f64(buf, 32, 1e300, 1);
        put_f64(buf, 40, -0.0, 1);
        write_array_dataset(file, "rank1_f64_be_3", f64_be, 1, d3, 1, space2, buf);
    }
    {
        const hsize_t d3[1] = {3};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 3 * 8];
        put_uint(buf, 0, 0, 8, 0);
        put_uint(buf, 8, 9007199254740993ULL, 8, 0);
        put_uint(buf, 16, 9223372036854775808ULL, 8, 0);
        put_uint(buf, 24, 18446744073709551615ULL, 8, 0);
        put_uint(buf, 32, 18446744073709551613ULL, 8, 0);
        put_uint(buf, 40, 1234567890123456789ULL, 8, 0);
        write_array_dataset(file, "rank1_u64_3", u64_le, 1, d3, 1, space2, buf);
    }
    {
        const hsize_t d2[1] = {2};
        const hsize_t space3[1] = {3};
        unsigned char buf[3 * 2 * 4];
        put_i64(buf, 0, -123, 4, 1);
        put_i64(buf, 4, 2147483647LL, 4, 1);
        put_i64(buf, 8, -2147483648LL, 4, 1);
        put_i64(buf, 12, 0, 4, 1);
        put_i64(buf, 16, 7, 4, 1);
        put_i64(buf, 20, -7, 4, 1);
        write_array_dataset(file, "rank1_i32_be_2", i32_be, 1, d2, 1, space3, buf);
    }
    {
        const hsize_t d3[1] = {3};
        const size_t count = 2501;
        const hsize_t space[1] = {(hsize_t)count};
        unsigned char *buf = (unsigned char *)calloc(count, 3 * 2);
        if (!buf) fail("calloc paged array");
        for (size_t i = 0; i < count; ++i) {
            for (int k = 0; k < 3; ++k) {
                put_i64(buf, i * 6 + (size_t)k * 2, (int64_t)(i * 10 + (size_t)k + 1), 2, 0);
            }
        }
        write_array_dataset(file, "rank1_i16_3_paged", i16_le, 1, d3, 1, space, buf);
        free(buf);
    }
    {
        const hsize_t d3x5x13[3] = {3, 5, 13};
        const hsize_t space2[1] = {2};
        unsigned char *buf = (unsigned char *)calloc(2, 195 * 4);
        if (!buf) fail("calloc 3d array");
        for (int r = 0; r < 2; ++r) {
            for (int i = 0; i < 195; ++i) {
                put_i64(buf, (size_t)r * 195 * 4 + (size_t)i * 4,
                        r == 0 ? i : 1000 + i, 4, 0);
            }
        }
        write_array_dataset(file, "rank1_i32_3x5x13", i32_le, 3, d3x5x13, 1, space2, buf);
        free(buf);
    }
    {
        const hsize_t d4[1] = {4};
        const hsize_t space3[1] = {3};
        unsigned char buf[3 * 4 * 4];
        const uint64_t vals[12] = {
            0, 1, 2, (uint64_t)(int64_t)-7,
            1, 7, 0, (uint64_t)(int64_t)-1,
            2, 2, 2, 2};
        for (int i = 0; i < 12; ++i) put_uint(buf, (size_t)i * 4, vals[i], 4, 0);
        write_array_dataset(file, "rank1_enum_i32_4", enum_i32, 1, d4, 1, space3, buf);
    }
    {
        const hsize_t d3[1] = {3};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 3 * 8];
        put_uint(buf, 0, 0, 8, 1);
        put_uint(buf, 8, 9007199254740993ULL, 8, 1);
        put_uint(buf, 16, 18446744073709551615ULL, 8, 1);
        put_uint(buf, 24, 18446744073709551613ULL, 8, 1);
        put_uint(buf, 32, 9223372036854775808ULL, 8, 1);
        put_uint(buf, 40, 7, 8, 1);
        write_array_dataset(file, "rank1_enum_u64_be_3", enum_u64_be, 1, d3, 1, space2, buf);
    }
    {
        const hsize_t d3[1] = {3};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 3 * 12];
        memset(buf, 0, sizeof(buf));
        put_fixed_string(buf, 0, 12, "alpha", H5T_STR_NULLPAD);
        put_fixed_string(buf, 12, 12, "beta", H5T_STR_NULLPAD);
        put_fixed_string(buf, 24, 12, "x", H5T_STR_NULLPAD);
        put_fixed_string(buf, 36, 12, "", H5T_STR_NULLPAD);
        put_fixed_string(buf, 48, 12, "a\tb\n", H5T_STR_NULLPAD);
        put_fixed_string(buf, 60, 12, "q\"\\", H5T_STR_NULLPAD);
        write_array_dataset(file, "rank1_fixed_ascii_3", str_ascii_nullpad, 1, d3, 1, space2,
                            buf);
    }
    {
        hid_t str_ascii_nullterm = make_fixed_string(8, H5T_STR_NULLTERM, H5T_CSET_ASCII);
        const hsize_t d2[1] = {2};
        const hsize_t space1[1] = {1};
        unsigned char buf[2 * 8];
        memset(buf, 0, sizeof(buf));
        put_fixed_string(buf, 0, 8, "hello", H5T_STR_NULLTERM);
        put_fixed_string(buf, 8, 8, "abc", H5T_STR_NULLTERM);
        write_array_dataset(file, "rank1_fixed_nullterm_2", str_ascii_nullterm, 1, d2, 1, space1,
                            buf);
        H5Tclose(str_ascii_nullterm);
    }
    {
        const hsize_t d2x2[2] = {2, 2};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 4 * 16];
        memset(buf, 0, sizeof(buf));
        put_fixed_string(buf, 0, 16, "中文", H5T_STR_NULLPAD);
        put_fixed_string(buf, 16, 16, "a\tb", H5T_STR_NULLPAD);
        put_fixed_string(buf, 32, 16, "line\n", H5T_STR_NULLPAD);
        put_fixed_string(buf, 48, 16, "q\"\\", H5T_STR_NULLPAD);
        put_fixed_string(buf, 64, 16, "", H5T_STR_NULLPAD);
        put_fixed_string(buf, 80, 16, "hello", H5T_STR_NULLPAD);
        put_fixed_string(buf, 96, 16, "世界", H5T_STR_NULLPAD);
        put_fixed_string(buf, 112, 16, "x", H5T_STR_NULLPAD);
        write_array_dataset(file, "rank1_fixed_utf8_2x2", str_utf8_nullpad, 2, d2x2, 1, space2,
                            buf);
    }
    {
        const hsize_t d3[1] = {3};
        const hsize_t space1[1] = {1};
        unsigned char buf[3 * 8];
        memset(buf, ' ', sizeof(buf));
        put_fixed_string(buf, 0, 8, "pad", H5T_STR_SPACEPAD);
        put_fixed_string(buf, 8, 8, "x y", H5T_STR_SPACEPAD);
        put_fixed_string(buf, 16, 8, "", H5T_STR_SPACEPAD);
        write_array_dataset(file, "rank1_fixed_spacepad_3", str_ascii_spacepad, 1, d3, 1, space1,
                            buf);
    }
    {
        const hsize_t d3[1] = {3};
        const hsize_t space2x2[2] = {2, 2};
        unsigned char buf[4 * 3 * 4];
        for (int i = 0; i < 12; ++i) put_i64(buf, (size_t)i * 4, i, 4, 0);
        write_array_dataset(file, "rank2_metadata_i32", i32_le, 1, d3, 2, space2x2, buf);
    }

    /* Unsupported Array base types keep complete structure metadata. */
    {
        const hsize_t inner_d[1] = {2};
        hid_t inner = H5Tarray_create2(f32_le, 1, inner_d);
        check(inner, "H5Tarray_create2 inner");
        const hsize_t outer_d[1] = {3};
        hid_t outer = H5Tarray_create2(inner, 1, outer_d);
        check(outer, "H5Tarray_create2 nested");
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 6 * 4];
        memset(buf, 0, sizeof(buf));
        write_array_dataset_type(file, "unsupported_nested_array", outer, 1, space2, buf);
        H5Tclose(outer);
        H5Tclose(inner);
    }
    {
        hid_t comp = H5Tcreate(H5T_COMPOUND, 8);
        check(comp, "H5Tcreate comp array base");
        check(H5Tinsert(comp, "a", 0, i32_le), "H5Tinsert comp a");
        check(H5Tinsert(comp, "b", 4, f32_le), "H5Tinsert comp b");
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 16];
        memset(buf, 0, sizeof(buf));
        write_array_dataset(file, "unsupported_array_compound", comp, 1, d2, 1, space2, buf);
        H5Tclose(comp);
    }
    {
        hid_t ref = H5Tcopy(H5T_STD_REF_OBJ);
        check(ref, "H5Tcopy ref");
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        write_array_dataset(file, "unsupported_array_ref", ref, 1, d2, 1, space2, NULL);
        H5Tclose(ref);
    }
    {
        hid_t opaque = H5Tcreate(H5T_OPAQUE, 4);
        check(opaque, "H5Tcreate opaque");
        check(H5Tset_tag(opaque, "raw4"), "H5Tset_tag");
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 8];
        memset(buf, 0, sizeof(buf));
        write_array_dataset(file, "unsupported_array_opaque", opaque, 1, d2, 1, space2, buf);
        H5Tclose(opaque);
    }
    {
        hid_t bits = H5Tcopy(H5T_STD_B8LE);
        check(bits, "H5Tcopy bitfield");
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 2];
        memset(buf, 0, sizeof(buf));
        write_array_dataset(file, "unsupported_array_bitfield", bits, 1, d2, 1, space2, buf);
        H5Tclose(bits);
    }
    {
        hid_t odd_int = make_int_type(2, 1, 0);
        check(H5Tset_precision(odd_int, 12), "odd_int precision");
        const hsize_t d4[1] = {4};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 8];
        memset(buf, 0, sizeof(buf));
        write_array_dataset(file, "unsupported_array_odd_int", odd_int, 1, d4, 1, space2, buf);
        H5Tclose(odd_int);
    }
    {
        hid_t odd_base = make_int_type(2, 1, 0);
        check(H5Tset_precision(odd_base, 12), "odd_enum_base precision");
        const char *names[] = {"Five", "Nine"};
        const uint64_t values[] = {5, 9};
        hid_t odd_enum = make_enum_type(odd_base, 0, names, values, 2);
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        unsigned char buf[2 * 4];
        memset(buf, 0, sizeof(buf));
        write_array_dataset(file, "unsupported_array_odd_enum", odd_enum, 1, d2, 1, space2, buf);
        H5Tclose(odd_enum);
        H5Tclose(odd_base);
    }
    {
        hid_t vstr = H5Tcopy(H5T_C_S1);
        check(vstr, "H5Tcopy vstr");
        check(H5Tset_size(vstr, H5T_VARIABLE), "H5Tset_size variable");
        check(H5Tset_cset(vstr, H5T_CSET_UTF8), "H5Tset_cset variable");
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        write_array_dataset(file, "unsupported_array_vstr", vstr, 1, d2, 1, space2, NULL);
        H5Tclose(vstr);
    }
    {
        hid_t vlen = H5Tvlen_create(i32_le);
        check(vlen, "H5Tvlen_create");
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        write_array_dataset(file, "unsupported_array_vlen", vlen, 1, d2, 1, space2, NULL);
        H5Tclose(vlen);
    }
    {
        hid_t complex_base = H5Tcomplex_create(f32_le);
        check(complex_base, "H5Tcomplex_create");
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        write_array_dataset(file, "unsupported_array_complex", complex_base, 1, d2, 1, space2,
                            NULL);
        H5Tclose(complex_base);
    }

    /* Array attributes on root Group, ordinary Group, Dataset and Named Datatype. */
    {
        const hsize_t d3[1] = {3};
        const hsize_t d2[1] = {2};
        const hsize_t d2x2[2] = {2, 2};
        const hsize_t space2[1] = {2};
        const hsize_t space2x2[2] = {2, 2};
        unsigned char f3[3 * 4];
        put_f32(f3, 0, 1.5f, 0);
        put_f32(f3, 4, -2.25f, 0);
        put_f32(f3, 8, 3.75f, 0);
        add_array_attr(file, "root_scalar_arr_f32_3", f32_le, 1, d3, 0, NULL, f3);

        unsigned char i4[4 * 4];
        for (int i = 0; i < 4; ++i) put_i64(i4, (size_t)i * 4, i + 1, 4, 0);
        add_array_attr(file, "root_rank1_arr_i32_2", i32_le, 1, d2, 1, space2, i4);
        unsigned char i8[4 * 2 * 4];
        for (int i = 0; i < 8; ++i) put_i64(i8, (size_t)i * 4, i, 4, 0);
        add_array_attr(file, "root_rank2_arr_i32_2", i32_le, 1, d2, 2, space2x2, i8);
        unsigned char common_root[2 * 4];
        put_i64(common_root, 0, -1, 4, 0);
        put_i64(common_root, 4, 42, 4, 0);
        add_array_attr(file, "common_scalar_arr", i32_le, 1, d2, 0, NULL, common_root);

        hid_t group = H5Gcreate2(file, "attrs_group", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        check(group, "H5Gcreate2 attrs_group");
        add_array_attr(group, "grp_scalar_arr_f32_3", f32_le, 1, d3, 0, NULL, f3);
        unsigned char common_group[2 * 4];
        put_i64(common_group, 0, 7, 4, 0);
        put_i64(common_group, 4, 8, 4, 0);
        add_array_attr(group, "common_scalar_arr", i32_le, 1, d2, 0, NULL, common_group);
        unsigned char i6[2 * 3 * 4];
        for (int i = 0; i < 6; ++i) put_i64(i6, (size_t)i * 4, i * 2 - 3, 4, 0);
        add_array_attr(group, "grp_rank1_arr_i32_3", i32_le, 1, d3, 1, space2, i6);
        unsigned char i12[2 * 2 * 3 * 4];
        memset(i12, 0, sizeof(i12));
        add_array_attr(group, "grp_rank2_arr_i32_3", i32_le, 1, d3, 2, space2x2, i12);

        unsigned char enum_attr[4 * 4];
        const uint64_t evals[4] = {0, 1, 2, (uint64_t)(int64_t)-7};
        for (int i = 0; i < 4; ++i) put_uint(enum_attr, (size_t)i * 4, evals[i], 4, 0);
        add_array_attr(group, "grp_scalar_arr_enum_i32_4", enum_i32, 1, (const hsize_t[]){4}, 0,
                       NULL, enum_attr);

        unsigned char str_attr[2 * 2 * 16];
        memset(str_attr, 0, sizeof(str_attr));
        put_fixed_string(str_attr, 0, 16, "中文", H5T_STR_NULLPAD);
        put_fixed_string(str_attr, 16, 16, "a\tb", H5T_STR_NULLPAD);
        put_fixed_string(str_attr, 32, 16, "line\n", H5T_STR_NULLPAD);
        put_fixed_string(str_attr, 48, 16, "q\"\\", H5T_STR_NULLPAD);
        add_array_attr(group, "grp_rank1_arr_string_2x2", str_utf8_nullpad, 2, d2x2, 1, space2,
                       str_attr);

        const size_t large_count = 20;
        const hsize_t large_space[1] = {(hsize_t)large_count};
        unsigned char *large = (unsigned char *)calloc(large_count, 3 * 2);
        if (!large) fail("calloc large arr attr");
        for (size_t r = 0; r < large_count; ++r) {
            for (int k = 0; k < 3; ++k)
                put_i64(large, r * 6 + (size_t)k * 2, (int64_t)(r * 3 + (size_t)k), 2, 0);
        }
        add_array_attr(group, "grp_large_arr_needs_explicit", i16_le, 1, d3, 1, large_space,
                       large);
        free(large);

        const size_t over_count = 2500;
        const hsize_t over_space[1] = {(hsize_t)over_count};
        unsigned char *over = (unsigned char *)calloc(over_count, 3 * 2);
        if (!over) fail("calloc over arr attr");
        for (size_t r = 0; r < over_count; ++r) {
            for (int k = 0; k < 3; ++k)
                put_i64(over, r * 6 + (size_t)k * 2, (int64_t)(r + (size_t)k), 2, 0);
        }
        add_array_attr(group, "grp_over_budget_arr", i16_le, 1, d3, 1, over_space, over);
        free(over);

        hid_t opaque = H5Tcreate(H5T_OPAQUE, 4);
        check(opaque, "H5Tcreate opaque attr");
        check(H5Tset_tag(opaque, "raw4"), "H5Tset_tag attr");
        unsigned char raw[2 * 4] = {0};
        add_array_attr(group, "grp_unsupported_arr_opaque", opaque, 1, d2, 0, NULL, raw);
        H5Tclose(opaque);
        H5Gclose(group);
    }
    {
        hid_t dset = H5Dopen2(file, "scalar_f32_3", H5P_DEFAULT);
        check(dset, "H5Dopen2 scalar_f32_3");
        const hsize_t d2[1] = {2};
        const hsize_t d2x2[2] = {2, 2};
        const hsize_t space2[1] = {2};
        const hsize_t space2x2[2] = {2, 2};
        unsigned char i2[2 * 4];
        put_i64(i2, 0, -5, 4, 0);
        put_i64(i2, 4, 6, 4, 0);
        add_array_attr(dset, "ds_scalar_arr_i32_2", i32_le, 1, d2, 0, NULL, i2);
        unsigned char i4[4 * 4];
        for (int i = 0; i < 4; ++i) put_i64(i4, (size_t)i * 4, i + 1, 4, 0);
        add_array_attr(dset, "ds_rank1_arr_i32_2", i32_le, 1, d2, 1, space2, i4);
        unsigned char i8[8 * 4] = {0};
        add_array_attr(dset, "ds_rank2_arr_i32_2", i32_le, 1, d2, 2, space2x2, i8);
        H5Dclose(dset);
    }
    {
        const hsize_t d2x3[2] = {2, 3};
        hid_t named = H5Tarray_create2(i32_le, 2, d2x3);
        check(named, "H5Tarray_create2 named");
        check(H5Tcommit2(file, "named_array_i32_2x3", named, H5P_DEFAULT, H5P_DEFAULT,
                         H5P_DEFAULT),
              "H5Tcommit2 named array");
        const hsize_t d2[1] = {2};
        const hsize_t space2[1] = {2};
        const hsize_t space2x2[2] = {2, 2};
        unsigned char i2[2 * 2];
        put_i64(i2, 0, -8, 2, 0);
        put_i64(i2, 2, 9, 2, 0);
        add_array_attr(named, "nt_scalar_arr_i16_2", i16_le, 1, d2, 0, NULL, i2);
        unsigned char i4[4 * 2];
        for (int i = 0; i < 4; ++i) put_i64(i4, (size_t)i * 2, i, 2, 0);
        add_array_attr(named, "nt_rank1_arr_i16_2", i16_le, 1, d2, 1, space2, i4);
        unsigned char i8[8 * 2] = {0};
        add_array_attr(named, "nt_rank2_arr_i16_2", i16_le, 1, d2, 2, space2x2, i8);
        H5Tclose(named);
    }

    H5Tclose(str_ascii_spacepad);
    H5Tclose(str_utf8_nullpad);
    H5Tclose(str_ascii_nullpad);
    H5Tclose(enum_u64_be);
    H5Tclose(u64_be);
    H5Tclose(enum_i32);
    H5Tclose(f64_be);
    H5Tclose(f32_le);
    H5Tclose(u64_le);
    H5Tclose(i32_be);
    H5Tclose(i32_le);
    H5Tclose(i16_le);
    H5Fclose(file);
    return 0;
}
