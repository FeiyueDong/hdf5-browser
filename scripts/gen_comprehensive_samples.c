/*
 * Generates the small H04-6 comprehensive verification sample
 * (tests/samples/comprehensive.h5): mixed Compound (Int32/Float64/Enum/
 * FixedString/Array(Float32,[3])/UInt64), padded/non-contiguous offsets,
 * definition order != offset order, LE/BE, multidim Array member order and
 * standalone Array datasets/attributes.
 *
 * Build: cc -std=c11 -O2 scripts/gen_comprehensive_samples.c -lhdf5 -o /tmp/gen_comp
 * Usage: /tmp/gen_comp tests/samples/comprehensive.h5
 */
#include <hdf5.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void fail(const char *what) {
    fprintf(stderr, "gen_comprehensive_samples: %s failed\n", what);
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

static void write_dataset_raw(hid_t file, const char *name, hid_t type, int rank,
                              const hsize_t *dims, const void *buffer) {
    hid_t space = rank == 0 ? H5Screate(H5S_SCALAR)
                            : H5Screate_simple(rank, dims, NULL);
    check(space, "H5Screate dataset");
    hid_t dset = H5Dcreate2(file, name, type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    check(dset, "H5Dcreate2 dataset");
    if (buffer) check(H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, buffer),
                      "H5Dwrite dataset");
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
    if (buffer) check(H5Awrite(attr, type, buffer), "H5Awrite attr");
    H5Aclose(attr);
    H5Sclose(space);
}

#define MIXED_SIZE 64

static void fill_mixed_record(unsigned char *rec, int64_t id, uint64_t status, uint64_t big,
                              double ratio, const char *label, float a0, float a1, float a2) {
    memset(rec, 0, MIXED_SIZE);
    put_i64(rec, 0, id, 4, 0);
    put_uint(rec, 4, status, 4, 0);
    put_uint(rec, 8, big, 8, 0);
    put_f64(rec, 16, ratio, 0);
    put_fixed_string(rec, 36, 12, label, H5T_STR_NULLPAD);
    put_f32(rec, 48, a0, 0);
    put_f32(rec, 52, a1, 0);
    put_f32(rec, 56, a2, 0);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s output.h5\n", argv[0]);
        return 2;
    }
    hid_t file = H5Fcreate(argv[1], H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
    check(file, "H5Fcreate");

    hid_t i16_le = make_int_type(2, 1, 0);
    hid_t i16_be = make_int_type(2, 1, 1);
    hid_t i32_le = make_int_type(4, 1, 0);
    hid_t f32_le = H5Tcopy(H5T_IEEE_F32LE);
    hid_t f32_be = H5Tcopy(H5T_IEEE_F32BE);
    check(f32_le, "H5Tcopy f32le");
    check(f32_be, "H5Tcopy f32be");
    hid_t u64_be = make_int_type(8, 0, 1);

    const char *status_names[] = {"Normal", "Warning", "Critical", "Neg"};
    const uint64_t status_values[] = {0, 1, 2, (uint64_t)(int64_t)-7};
    hid_t enum_i32 = make_enum_type(i32_le, 0, status_names, status_values, 4);
    const char *big_names[] = {"Zero", "Above53", "Max"};
    const uint64_t big_values[] = {0, 9007199254740993ULL, 18446744073709551615ULL};
    hid_t enum_u64_be = make_enum_type(u64_be, 1, big_names, big_values, 3);

    hid_t str_utf8_12 = make_fixed_string(12, H5T_STR_NULLPAD, H5T_CSET_UTF8);
    hid_t str_ascii_nullterm = make_fixed_string(8, H5T_STR_NULLTERM, H5T_CSET_ASCII);

    const hsize_t accel_dims[1] = {3};
    hid_t accel_type = H5Tarray_create2(f32_le, 1, accel_dims);
    check(accel_type, "H5Tarray_create2 accel");

    /* Mixed Compound type: definition order != offset order and padded layout. */
    hid_t mixed_type = H5Tcreate(H5T_COMPOUND, MIXED_SIZE);
    check(mixed_type, "H5Tcreate mixed");
    check(H5Tinsert(mixed_type, "label", 36, str_utf8_12), "insert label");
    check(H5Tinsert(mixed_type, "big", 8, H5T_STD_U64LE), "insert big");
    check(H5Tinsert(mixed_type, "status", 4, enum_i32), "insert status");
    check(H5Tinsert(mixed_type, "id", 0, H5T_STD_I32LE), "insert id");
    check(H5Tinsert(mixed_type, "accel", 48, accel_type), "insert accel");
    check(H5Tinsert(mixed_type, "ratio", 16, H5T_IEEE_F64LE), "insert ratio");

    /* Rank 1 mixed Compound: 1005 records (pagination boundary 1000 / end 5). */
    {
        const size_t count = 1005;
        const hsize_t dims[1] = {(hsize_t)count};
        unsigned char *recs = (unsigned char *)calloc(count, MIXED_SIZE);
        if (!recs) fail("calloc compound_rank1");
        const uint64_t status_cycle[] = {0, 1, 2, 7, (uint64_t)(int64_t)-7,
                                         (uint64_t)(int64_t)-1};
        const char *labels[] = {"alpha", "a\tb\n\"q\"\\中", "", "row"};
        for (size_t i = 0; i < count; ++i) {
            unsigned char *rec = recs + i * MIXED_SIZE;
            uint64_t big = 0;
            if (i == 0) big = 0;
            else if (i == 1) big = 9007199254740993ULL;
            else if (i == 2) big = UINT64_MAX;
            else if (i == 3) big = UINT64_MAX - 2;
            else big = 1000000000000000007ULL + (uint64_t)i;
            char label_buf[16];
            const char *label = labels[i < 4 ? i : 3];
            if (i >= 4) {
                snprintf(label_buf, sizeof(label_buf), "rec%03d", (int)i);
                label = label_buf;
            }
            fill_mixed_record(rec, (int64_t)i, status_cycle[i % 6], big,
                              (double)i * 0.25 - 10.0, label,
                              (float)i + 0.5f, -((float)i + 0.25f), (float)i * 0.125f);
        }
        write_dataset_raw(file, "compound_rank1", mixed_type, 1, dims, recs);
        free(recs);
    }

    /* Scalar mixed Compound. */
    {
        unsigned char rec[MIXED_SIZE];
        fill_mixed_record(rec, 42, 2, UINT64_MAX - 2, 2.5, "标\t签\n\"x\"", 0.125f, -0.25f, 0.5f);
        write_dataset_raw(file, "compound_scalar_mixed", mixed_type, 0, NULL, rec);
    }

    /* BE Compound with multi-dimensional Array member [2,3] and UInt64 Enum. */
    {
        const hsize_t array2d_dims[2] = {2, 3};
        hid_t array2d = H5Tarray_create2(i16_be, 2, array2d_dims);
        check(array2d, "H5Tarray_create2 be 2d");
        hid_t be_type = H5Tcreate(H5T_COMPOUND, 48);
        check(be_type, "H5Tcreate be compound");
        check(H5Tinsert(be_type, "u64_be", 0, u64_be), "insert u64_be");
        check(H5Tinsert(be_type, "status_u64_be", 8, enum_u64_be), "insert status_u64_be");
        check(H5Tinsert(be_type, "scale", 16, f32_be), "insert scale");
        check(H5Tinsert(be_type, "array2d", 24, array2d), "insert array2d");
        check(H5Tinsert(be_type, "text", 40, str_ascii_nullterm), "insert text");

        unsigned char recs[5][48];
        memset(recs, 0, sizeof(recs));
        const uint64_t u64s[5] = {1, 9007199254740993ULL, UINT64_MAX, 0,
                                  18446744073709551613ULL};
        const uint64_t sts[5] = {0, 9007199254740993ULL, UINT64_MAX, 7, 0};
        const float scales[5] = {1.25f, -2.5f, 0.0f, -0.0f, 1.0e10f};
        const char *texts[5] = {"abc", "a\tb", "q\"\\", "", "last"};
        for (int i = 0; i < 5; ++i) {
            unsigned char *rec = recs[i];
            put_uint(rec, 0, u64s[i], 8, 1);
            put_uint(rec, 8, sts[i], 8, 1);
            put_f32(rec, 16, scales[i], 1);
            for (int k = 0; k < 6; ++k) {
                put_i64(rec, 24 + (size_t)k * 2, (int64_t)(i * 100 + k), 2, 1);
            }
            put_fixed_string(rec, 40, 8, texts[i], H5T_STR_NULLTERM);
        }
        const hsize_t dims[1] = {5};
        write_dataset_raw(file, "compound_be_array2d", be_type, 1, dims, recs);
        H5Tclose(be_type);
        H5Tclose(array2d);
    }

    /* Compound with Array(Enum), Array(FixedString) and Array(UInt16) members. */
    {
        const hsize_t d2[1] = {2};
        hid_t enum_arr = H5Tarray_create2(enum_i32, 1, d2);
        check(enum_arr, "H5Tarray_create2 enum enum");
        hid_t str_arr = H5Tarray_create2(str_utf8_12, 1, d2);
        check(str_arr, "H5Tarray_create2 str arr");
        hid_t u16_arr = H5Tarray_create2(H5T_STD_U16LE, 1, d2);
        check(u16_arr, "H5Tarray_create2 u16 arr");
        hid_t var_type = H5Tcreate(H5T_COMPOUND, 40);
        check(var_type, "H5Tcreate array variants");
        check(H5Tinsert(var_type, "enum_arr", 0, enum_arr), "insert enum_arr");
        check(H5Tinsert(var_type, "str_arr", 8, str_arr), "insert str_arr");
        check(H5Tinsert(var_type, "int_arr", 32, u16_arr), "insert int_arr");
        unsigned char recs[2][40];
        memset(recs, 0, sizeof(recs));
        put_uint(recs[0], 0, 0, 4, 0);
        put_uint(recs[0], 4, 2, 4, 0);
        put_fixed_string(recs[0], 8, 12, "a\tb", H5T_STR_NULLPAD);
        put_fixed_string(recs[0], 20, 12, "中文", H5T_STR_NULLPAD);
        put_uint(recs[0], 32, 1, 2, 0);
        put_uint(recs[0], 34, 65535, 2, 0);
        put_uint(recs[1], 0, 7, 4, 0);
        put_i64(recs[1], 4, -7, 4, 0);
        put_fixed_string(recs[1], 8, 12, "q\"\\", H5T_STR_NULLPAD);
        put_fixed_string(recs[1], 20, 12, "line\n", H5T_STR_NULLPAD);
        put_uint(recs[1], 32, 0, 2, 0);
        put_uint(recs[1], 34, 42, 2, 0);
        write_dataset_raw(file, "compound_array_variants", var_type, 1, (const hsize_t[]){2},
                          recs);
        H5Tclose(var_type);
        H5Tclose(u16_arr);
        H5Tclose(str_arr);
        H5Tclose(enum_arr);
    }

    /* Standalone Array Dataset + Attribute combination. */
    {
        const hsize_t d3[1] = {3};
        unsigned char buf[3 * 4];
        put_f32(buf, 0, 7.5f, 0);
        put_f32(buf, 4, -1.5f, 0);
        put_f32(buf, 8, 2.25f, 0);
        hid_t arr3 = H5Tarray_create2(f32_le, 1, d3);
        check(arr3, "H5Tarray_create2 standalone scalar");
        write_dataset_raw(file, "standalone_array_scalar", arr3, 0, NULL, buf);
        H5Tclose(arr3);
        hsize_t d1[1] = {1};
        (void)d1;

        const hsize_t d2x2[2] = {2, 2};
        unsigned char grid[4 * 4];
        for (int i = 0; i < 4; ++i) put_i64(grid, (size_t)i * 4, i * 2 + 1, 4, 0);
        hid_t attr_array_2x3 = H5Tarray_create2(i32_le, 2, (const hsize_t[]){2, 3});
        check(attr_array_2x3, "H5Tarray_create2 attr 2x3");
        unsigned char comp_attr[6 * 4];
        for (int i = 0; i < 6; ++i) put_i64(comp_attr, (size_t)i * 4, i + 1, 4, 0);
        add_attr_raw(file, "standalone_array_attr_scalar", attr_array_2x3, 0, NULL, comp_attr);
        (void)d2x2;
        (void)grid;
        H5Tclose(attr_array_2x3);
    }
    {
        const hsize_t array_dims[2] = {2, 3};
        hid_t arr2x3 = H5Tarray_create2(f32_le, 2, array_dims);
        check(arr2x3, "H5Tarray_create2 standalone rank1");
        const hsize_t space3[1] = {3};
        unsigned char *buf = (unsigned char *)calloc(3, 6 * 4);
        if (!buf) fail("calloc standalone rank1");
        for (int r = 0; r < 3; ++r) {
            for (int k = 0; k < 6; ++k) {
                put_f32(buf, (size_t)(r * 6 + k) * 4, (float)(r * 10 + k), 0);
            }
        }
        write_dataset_raw(file, "standalone_array_rank1", arr2x3, 1, space3, buf);
        add_attr_raw(file, "standalone_array_attr_rank1", arr2x3, 1, space3, buf);
        free(buf);
        H5Tclose(arr2x3);
    }

    /* Compound + Array attributes on Group / Dataset / Rank 2 metadata. */
    {
        hid_t group = H5Gcreate2(file, "compound_group", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        check(group, "H5Gcreate2 compound_group");
        unsigned char scalar_rec[MIXED_SIZE];
        fill_mixed_record(scalar_rec, 7, 1, 9007199254740993ULL, -3.25, "grp\tattr",
                          1.0f, 2.0f, 3.0f);
        add_attr_raw(group, "grp_comp_scalar", mixed_type, 0, NULL, scalar_rec);

        unsigned char rank1_recs[3][MIXED_SIZE];
        fill_mixed_record(rank1_recs[0], 1, 0, 0, 1.5, "one", 4.0f, 5.0f, 6.0f);
        fill_mixed_record(rank1_recs[1], 2, 2, UINT64_MAX, -2.5, "two\tline", 7.0f, 8.0f, 9.0f);
        fill_mixed_record(rank1_recs[2], 3, (uint64_t)(int64_t)-7, 18446744073709551613ULL, 0.0,
                          "三", 10.0f, 11.0f, 12.0f);
        const hsize_t d3[1] = {3};
        add_attr_raw(group, "grp_comp_rank1", mixed_type, 1, d3, rank1_recs);
        const hsize_t d2x2[2] = {2, 2};
        unsigned char rank2_recs[4][MIXED_SIZE];
        for (int i = 0; i < 4; ++i) memcpy(rank2_recs[i], rank1_recs[i % 3], MIXED_SIZE);
        add_attr_raw(group, "grp_comp_rank2", mixed_type, 2, d2x2, rank2_recs);
        H5Gclose(group);
    }
    {
        hid_t dset = H5Dopen2(file, "standalone_array_scalar", H5P_DEFAULT);
        check(dset, "H5Dopen2 standalone_array_scalar");
        unsigned char rec[MIXED_SIZE];
        fill_mixed_record(rec, 99, 2, UINT64_MAX, 12.5, "ds\tattr\n\"x\"", -1.0f, -2.0f, -3.0f);
        add_attr_raw(dset, "ds_comp_scalar", mixed_type, 0, NULL, rec);
        const hsize_t d2[1] = {2};
        unsigned char arr_attr[2 * 2 * 4];
        for (int i = 0; i < 4; ++i) put_f32(arr_attr, (size_t)i * 4, (float)(i + 1) * 0.5f, 0);
        hid_t arr2 = H5Tarray_create2(f32_le, 1, (const hsize_t[]){2});
        check(arr2, "H5Tarray_create2 ds attr");
        add_attr_raw(dset, "ds_array_attr_rank1", arr2, 1, d2, arr_attr);
        H5Tclose(arr2);
        H5Dclose(dset);
    }

    H5Tclose(accel_type);
    H5Tclose(str_ascii_nullterm);
    H5Tclose(str_utf8_12);
    H5Tclose(enum_u64_be);
    H5Tclose(enum_i32);
    H5Tclose(u64_be);
    H5Tclose(f32_be);
    H5Tclose(f32_le);
    H5Tclose(i32_le);
    H5Tclose(i16_be);
    H5Tclose(i16_le);
    H5Tclose(mixed_type);
    H5Fclose(file);
    return 0;
}
