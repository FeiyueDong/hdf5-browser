/*
 * Generates the small H04-3 Enum verification sample (tests/samples/enums.h5).
 * Uses the HDF5 C API directly so big-endian base types, UInt64 member values
 * above INT64_MAX and non-standard integer bases (width/precision/offset) can
 * be written exactly.
 *
 * Build: cc -std=c11 -O2 scripts/gen_enum_samples.c -lhdf5 -o /tmp/gen_enum
 * Usage: /tmp/gen_enum tests/samples/enums.h5
 */
#include <hdf5.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void fail(const char *what) {
    fprintf(stderr, "gen_enum_samples: %s failed\n", what);
    exit(1);
}

static hid_t copy_base(size_t size, int is_signed, int big) {
    const hid_t template_id =
        is_signed ? (size == 1 ? H5T_STD_I8LE
                               : (size == 2 ? H5T_STD_I16LE
                                            : (size == 4 ? H5T_STD_I32LE : H5T_STD_I64LE)))
                  : (size == 1 ? H5T_STD_U8LE
                               : (size == 2 ? H5T_STD_U16LE
                                            : (size == 4 ? H5T_STD_U32LE : H5T_STD_U64LE)));
    hid_t base = H5Tcopy(template_id);
    if (base < 0) fail("H5Tcopy base");
    if (H5Tset_order(base, big ? H5T_ORDER_BE : H5T_ORDER_LE) < 0) fail("H5Tset_order");
    return base;
}

static void encode_value(uint64_t raw_bits, size_t size, int big, unsigned char *out) {
    memset(out, 0, size);
    for (size_t i = 0; i < size; ++i) {
        const unsigned char byte = (unsigned char)((raw_bits >> (8 * i)) & 0xFFu);
        if (big) {
            out[size - 1 - i] = byte;
        } else {
            out[i] = byte;
        }
    }
}

static hid_t make_enum_type(hid_t base, int big, const char *const *names,
                            const uint64_t *values, size_t count) {
    const size_t size = (size_t)H5Tget_size(base);
    if (size == 0 || size > 8) fail("unexpected base size");
    hid_t type = H5Tenum_create(base);
    if (type < 0) fail("H5Tenum_create");
    for (size_t i = 0; i < count; ++i) {
        unsigned char raw[8];
        encode_value(values[i], size, big, raw);
        if (H5Tenum_insert(type, names[i], raw) < 0) fail("H5Tenum_insert");
    }
    return type;
}

static void write_dataset(hid_t file, const char *name, hid_t type, int big, int rank,
                          const hsize_t *dims, const uint64_t *values, size_t count) {
    hid_t space = rank == 0 ? H5Screate(H5S_SCALAR)
                            : H5Screate_simple(rank, dims, NULL);
    if (space < 0) fail("H5Screate dataset");
    hid_t dset = H5Dcreate2(file, name, type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    if (dset < 0) fail("H5Dcreate2 dataset");
    const size_t size = (size_t)H5Tget_size(type);
    unsigned char *buffer = (unsigned char *)calloc(count, size);
    if (!buffer) fail("calloc dataset");
    for (size_t i = 0; i < count; ++i) {
        encode_value(values[i], size, big, buffer + i * size);
    }
    if (H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, buffer) < 0)
        fail("H5Dwrite dataset");
    free(buffer);
    H5Dclose(dset);
    H5Sclose(space);
}

static void add_attr(hid_t object, const char *name, hid_t type, int big, int rank,
                     const hsize_t *dims, const uint64_t *values, size_t count) {
    hid_t space = rank == 0 ? H5Screate(H5S_SCALAR)
                            : H5Screate_simple(rank, dims, NULL);
    if (space < 0) fail("H5Screate attr");
    hid_t attr = H5Acreate2(object, name, type, space, H5P_DEFAULT, H5P_DEFAULT);
    if (attr < 0) fail("H5Acreate2 attr");
    const size_t size = (size_t)H5Tget_size(type);
    unsigned char *buffer = (unsigned char *)calloc(count, size);
    if (!buffer) fail("calloc attr");
    for (size_t i = 0; i < count; ++i) {
        encode_value(values[i], size, big, buffer + i * size);
    }
    if (H5Awrite(attr, type, buffer) < 0) fail("H5Awrite attr");
    free(buffer);
    H5Aclose(attr);
    H5Sclose(space);
}

static void close_type(hid_t *type, hid_t base) {
    H5Tclose(*type);
    H5Tclose(base);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s output.h5\n", argv[0]);
        return 2;
    }
    hid_t file = H5Fcreate(argv[1], H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
    if (file < 0) fail("H5Fcreate");

    /* Root Group Enum attributes: scalar, array (big-endian base), large array. */
    {
        const char *names[] = {"Normal", "Warning", "Critical", "Neg"};
        const uint64_t values[] = {0, 1, 2, (uint64_t)(int64_t)-7};
        hid_t base = copy_base(4, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 4);
        const uint64_t data[] = {1};
        add_attr(file, "group_enum_scalar", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Zero", "Critical", "Ten", "Neg"};
        const uint64_t values[] = {0, 2, 10, (uint64_t)(int64_t)-3};
        hid_t base = copy_base(2, 1, 1);
        hid_t type = make_enum_type(base, 1, names, values, 4);
        const uint64_t data[] = {0, 2, 10, 7, (uint64_t)(int64_t)-3};
        const hsize_t dims[] = {5};
        add_attr(file, "group_enum_array", type, 1, 1, dims, data, 5);
        close_type(&type, base);
    }
    {
        const char *names[] = {"A", "B"};
        const uint64_t values[] = {0, 1};
        hid_t base = copy_base(1, 0, 0);
        hid_t type = make_enum_type(base, 0, names, values, 2);
        const size_t count = 2049;
        uint64_t *data = (uint64_t *)calloc(count, sizeof(uint64_t));
        if (!data) fail("calloc large attr");
        for (size_t i = 0; i < count; ++i) data[i] = (uint64_t)(i % 3);
        const hsize_t dims[] = {(hsize_t)count};
        add_attr(file, "group_enum_large", type, 0, 1, dims, data, count);
        free(data);
        close_type(&type, base);
    }

    /* Group with scalar / array / unsupported Enum attributes. */
    {
        hid_t group = H5Gcreate2(file, "group_attrs", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
        if (group < 0) fail("create group_attrs");
        {
            const char *names[] = {"Zero", "Max", "Mid"};
            const uint64_t values[] = {0, 4294967295ULL, 2147483648ULL};
            hid_t base = copy_base(4, 0, 1);
            hid_t type = make_enum_type(base, 1, names, values, 3);
            const uint64_t data[] = {4294967295ULL};
            add_attr(group, "ga_enum_scalar", type, 1, 0, NULL, data, 1);
            close_type(&type, base);
        }
        {
            const char *names[] = {"Neg", "Zero", "Pos"};
            const uint64_t values[] = {(uint64_t)(int64_t)-9007199254740993LL, 0,
                                       9007199254740993ULL};
            hid_t base = copy_base(8, 1, 0);
            hid_t type = make_enum_type(base, 0, names, values, 3);
            const uint64_t data[] = {(uint64_t)(int64_t)-9007199254740993LL, 0, 7,
                                     (uint64_t)(int64_t)-1};
            const hsize_t dims[] = {4};
            add_attr(group, "ga_enum_array", type, 0, 1, dims, data, 4);
            close_type(&type, base);
        }
        {
            const char *names[] = {"Five", "Nine"};
            const uint64_t values[] = {5, 9};
            hid_t base = copy_base(4, 1, 0);
            if (H5Tset_precision(base, 12) < 0) fail("H5Tset_precision unsupported attr");
            hid_t type = make_enum_type(base, 0, names, values, 2);
            const uint64_t data[] = {5};
            add_attr(group, "unsupported_enum_attr", type, 0, 0, NULL, data, 1);
            close_type(&type, base);
        }
        H5Gclose(group);
    }

    /* Supported scalar datasets covering all 8 base integer widths/signs/endian. */
    {
        const char *names[] = {"Zero", "NegOne", "Min", "Max"};
        const uint64_t values[] = {0, (uint64_t)(int64_t)-1, (uint64_t)(int64_t)-128, 127};
        hid_t base = copy_base(1, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 4);
        const uint64_t data[] = {(uint64_t)(int64_t)-128};
        write_dataset(file, "scalar_i8", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Zero", "Mid", "Max"};
        const uint64_t values[] = {0, 128, 255};
        hid_t base = copy_base(1, 0, 0);
        hid_t type = make_enum_type(base, 0, names, values, 3);
        const uint64_t data[] = {255};
        write_dataset(file, "scalar_u8", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Neg", "Zero", "Min", "Max"};
        const uint64_t values[] = {(uint64_t)(int64_t)-123, 0, (uint64_t)(int64_t)-32768,
                                   32767};
        hid_t base = copy_base(2, 1, 1);
        hid_t type = make_enum_type(base, 1, names, values, 4);
        const uint64_t data[] = {(uint64_t)(int64_t)-32768};
        write_dataset(file, "scalar_i16_be", type, 1, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Zero", "Max"};
        const uint64_t values[] = {0, 65535};
        hid_t base = copy_base(2, 0, 0);
        hid_t type = make_enum_type(base, 0, names, values, 2);
        const uint64_t data[] = {65535};
        write_dataset(file, "scalar_u16", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Normal", "Warning", "Critical", "Neg", "Min"};
        const uint64_t values[] = {0, 1, 2, (uint64_t)(int64_t)-7,
                                   (uint64_t)(int64_t)-2147483648LL};
        hid_t base = copy_base(4, 1, 1);
        hid_t type = make_enum_type(base, 1, names, values, 5);
        const uint64_t data[] = {(uint64_t)(int64_t)-2147483648LL};
        write_dataset(file, "scalar_i32_be", type, 1, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Zero", "Max"};
        const uint64_t values[] = {0, 4294967295ULL};
        hid_t base = copy_base(4, 0, 0);
        hid_t type = make_enum_type(base, 0, names, values, 2);
        const uint64_t data[] = {4294967295ULL};
        write_dataset(file, "scalar_u32", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Min", "Neg", "Zero", "Max"};
        const uint64_t values[] = {(uint64_t)INT64_MIN,
                                   (uint64_t)(int64_t)-9007199254740993LL, 0,
                                   (uint64_t)INT64_MAX};
        hid_t base = copy_base(8, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 4);
        const uint64_t data[] = {(uint64_t)(int64_t)-9007199254740993LL};
        write_dataset(file, "scalar_i64", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Zero", "Above53", "One63", "Big", "Max"};
        const uint64_t values[] = {0, 9007199254740993ULL, 9223372036854775808ULL,
                                   18446744073709551614ULL, 18446744073709551615ULL};
        hid_t base = copy_base(8, 0, 0);
        hid_t type = make_enum_type(base, 0, names, values, 5);
        const uint64_t data[] = {18446744073709551615ULL};
        write_dataset(file, "scalar_u64_le", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Zero", "Above53", "One63", "Big", "Max"};
        const uint64_t values[] = {0, 9007199254740993ULL, 9223372036854775808ULL,
                                   18446744073709551614ULL, 18446744073709551615ULL};
        hid_t base = copy_base(8, 0, 1);
        hid_t type = make_enum_type(base, 1, names, values, 5);
        const uint64_t data[] = {18446744073709551614ULL};
        write_dataset(file, "scalar_u64_be", type, 1, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Normal", "Warning", "Critical"};
        const uint64_t values[] = {0, 1, 2};
        hid_t base = copy_base(4, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 3);
        const uint64_t critical[] = {2};
        const uint64_t undefined_value[] = {7};
        write_dataset(file, "status_scalar_critical", type, 0, 0, NULL, critical, 1);
        write_dataset(file, "status_scalar_undefined", type, 0, 0, NULL, undefined_value, 1);
        close_type(&type, base);
    }

    /* Enum mapping cases: continuous, non-contiguous/unordered, negative, undefined. */
    {
        const char *names[] = {"Normal", "Warning", "Critical"};
        const uint64_t values[] = {0, 1, 2};
        hid_t base = copy_base(4, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 3);
        const uint64_t data[] = {0, 1, 2, 0, 2, 7, (uint64_t)(int64_t)-1};
        const hsize_t dims[] = {7};
        write_dataset(file, "status_i32", type, 0, 1, dims, data, 7);
        close_type(&type, base);
    }
    {
        const char *names[] = {"NinetyNine", "NegHuge", "NegSeven", "Zero", "Fifty", "Seven"};
        const uint64_t values[] = {99, (uint64_t)(int64_t)-9007199254740993LL,
                                   (uint64_t)(int64_t)-7, 0, 50, 7};
        hid_t base = copy_base(8, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 6);
        const uint64_t data[] = {99, (uint64_t)(int64_t)-7, 0, 50, 7, 42,
                                 (uint64_t)(int64_t)-9007199254740993LL,
                                 (uint64_t)(int64_t)-5000000000LL};
        const hsize_t dims[] = {8};
        write_dataset(file, "unordered_i64", type, 0, 1, dims, data, 8);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Max", "Above53", "One63", "Big", "Zero"};
        const uint64_t values[] = {18446744073709551615ULL, 9007199254740993ULL,
                                   9223372036854775808ULL, 18446744073709551614ULL, 0};
        const uint64_t data[] = {0, 9007199254740993ULL, 9223372036854775808ULL,
                                 18446744073709551615ULL, 18446744073709551614ULL,
                                 18446744073709551613ULL, 123456789ULL, 1};
        const hsize_t dims[] = {8};
        for (int big = 0; big <= 1; ++big) {
            hid_t base = copy_base(8, 0, big);
            hid_t type = make_enum_type(base, big, names, values, 5);
            write_dataset(file, big ? "u64_big_be" : "u64_big_le", type, big, 1, dims, data, 8);
            close_type(&type, base);
        }
    }
    {
        const char *names[] = {"Neg", "Min", "Max", "Zero"};
        const uint64_t values[] = {(uint64_t)(int64_t)-9007199254740993LL,
                                   (uint64_t)INT64_MIN, (uint64_t)INT64_MAX, 0};
        hid_t base = copy_base(8, 1, 1);
        hid_t type = make_enum_type(base, 1, names, values, 4);
        const uint64_t data[] = {(uint64_t)(int64_t)-9007199254740993LL,
                                 (uint64_t)INT64_MIN, (uint64_t)INT64_MAX, 0,
                                 (uint64_t)(int64_t)-1234567890123456789LL};
        const hsize_t dims[] = {5};
        write_dataset(file, "be_i64_array", type, 1, 1, dims, data, 5);
        close_type(&type, base);
    }

    /* 1D paged dataset (2501 elements) for pagination / local range / preview. */
    {
        const char *names[] = {"Normal", "Warning", "Critical"};
        const uint64_t values[] = {0, 1, 2};
        hid_t base = copy_base(4, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 3);
        const size_t count = 2501;
        uint64_t *data = (uint64_t *)calloc(count, sizeof(uint64_t));
        if (!data) fail("calloc paged");
        for (size_t i = 0; i < count; ++i) {
            switch (i % 5) {
                case 0: data[i] = 0; break;
                case 1: data[i] = 1; break;
                case 2: data[i] = 2; break;
                case 3: data[i] = 5; break;
                default: data[i] = (uint64_t)(int64_t)-1; break;
            }
        }
        const hsize_t dims[] = {(hsize_t)count};
        write_dataset(file, "paged_enum_i32", type, 0, 1, dims, data, count);
        free(data);
        close_type(&type, base);
    }

    /* 2D matrix for local windows / display index mapping. */
    {
        const char *names[] = {"Zero", "Ten", "Neg", "Fifty"};
        const uint64_t values[] = {0, 10, (uint64_t)(int64_t)-3, 50};
        hid_t base = copy_base(2, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 4);
        const uint64_t pattern[] = {0, 10, (uint64_t)(int64_t)-3, 50, 7};
        const hsize_t dims[] = {8, 10};
        uint64_t data[80];
        for (size_t r = 0; r < 8; ++r) {
            for (size_t c = 0; c < 10; ++c) {
                data[r * 10 + c] = pattern[(r + c) % 5];
            }
        }
        write_dataset(file, "matrix_enum_i16", type, 0, 2, dims, data, 80);
        close_type(&type, base);
    }

    /* 3D and 4D datasets for high-dimensional slicing. */
    {
        const char *names[] = {"Zero", "One", "Ten", "Big"};
        const uint64_t values[] = {0, 1, 10, 200};
        hid_t base = copy_base(1, 0, 0);
        hid_t type = make_enum_type(base, 0, names, values, 4);
        const uint64_t pattern[] = {0, 1, 10, 200, 7, 255};
        const hsize_t dims[] = {3, 4, 5};
        uint64_t data[60];
        for (size_t i = 0; i < 3; ++i) {
            for (size_t j = 0; j < 4; ++j) {
                for (size_t k = 0; k < 5; ++k) {
                    data[(i * 4 + j) * 5 + k] = pattern[(i + j + k) % 6];
                }
            }
        }
        write_dataset(file, "cube_enum_u8", type, 0, 3, dims, data, 60);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Zero", "Ten", "Neg"};
        const uint64_t values[] = {0, 10, (uint64_t)(int64_t)-3};
        hid_t base = copy_base(4, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 3);
        const uint64_t pattern[] = {0, 10, (uint64_t)(int64_t)-3, 99, (uint64_t)(int64_t)-3};
        const hsize_t dims[] = {2, 3, 4, 5};
        uint64_t data[2 * 3 * 4 * 5];
        for (size_t i = 0; i < 2; ++i)
            for (size_t j = 0; j < 3; ++j)
                for (size_t k = 0; k < 4; ++k)
                    for (size_t l = 0; l < 5; ++l)
                        data[((i * 3 + j) * 4 + k) * 5 + l] =
                            pattern[(i + j + k + l) % 5];
        write_dataset(file, "hyper_enum_i32", type, 0, 4, dims, data,
                      2 * 3 * 4 * 5);
        close_type(&type, base);
    }

    /* Dataset with Enum scalar/array attributes (dataset itself is Enum scalar). */
    {
        const char *names[] = {"Normal", "Warning", "Critical"};
        const uint64_t values[] = {0, 1, 2};
        hid_t base = copy_base(4, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 3);
        const uint64_t critical[] = {2};
        write_dataset(file, "annotated_enum_ds", type, 0, 0, NULL, critical, 1);
        hid_t dset = H5Dopen2(file, "annotated_enum_ds", H5P_DEFAULT);
        if (dset < 0) fail("open annotated_enum_ds");
        const uint64_t warning[] = {1};
        add_attr(dset, "ds_enum_scalar", type, 0, 0, NULL, warning, 1);
        H5Dclose(dset);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Zero", "Ten", "Neg"};
        const uint64_t values[] = {0, 10, (uint64_t)(int64_t)-3};
        hid_t base = copy_base(2, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 3);
        hid_t dset = H5Dopen2(file, "annotated_enum_ds", H5P_DEFAULT);
        if (dset < 0) fail("reopen annotated_enum_ds");
        const uint64_t data[] = {0, 10, (uint64_t)(int64_t)-3, 7};
        const hsize_t dims[] = {4};
        add_attr(dset, "ds_enum_array", type, 0, 1, dims, data, 4);
        H5Dclose(dset);
        close_type(&type, base);
    }

    /* Named Enum datatype with scalar/array attributes. */
    {
        const char *names[] = {"Normal", "Warning", "Critical", "Neg"};
        const uint64_t values[] = {0, 1, 2, (uint64_t)(int64_t)-7};
        hid_t base = copy_base(4, 1, 0);
        hid_t type = make_enum_type(base, 0, names, values, 4);
        if (H5Tcommit2(file, "named_enum_i32", type, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT) < 0)
            fail("commit named enum");
        const uint64_t scalar_value[] = {(uint64_t)(int64_t)-7};
        add_attr(type, "nt_enum_scalar", type, 0, 0, NULL, scalar_value, 1);
        const uint64_t array_value[] = {0, 1, 2, 7};
        const hsize_t dims[] = {4};
        add_attr(type, "nt_enum_array", type, 0, 1, dims, array_value, 4);
        const uint64_t ds_value[] = {1};
        write_dataset(file, "named_enum_dataset", type, 0, 0, NULL, ds_value, 1);
        close_type(&type, base);
    }

    /* Unsupported non-standard integer Enum bases (metadata must survive). */
    {
        const char *names[] = {"NegTwo", "Zero"};
        const uint64_t values[] = {(uint64_t)(int64_t)-2, 0};
        hid_t base = copy_base(4, 1, 0);
        if (H5Tset_size(base, 3) < 0) fail("H5Tset_size 3");
        if (H5Tset_precision(base, 24) < 0) fail("H5Tset_precision 24");
        hid_t type = make_enum_type(base, 0, names, values, 2);
        const uint64_t data[] = {(uint64_t)(int64_t)-2};
        write_dataset(file, "unsupported_width_enum", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Five", "Nine"};
        const uint64_t values[] = {5, 9};
        hid_t base = copy_base(4, 1, 0);
        if (H5Tset_precision(base, 12) < 0) fail("H5Tset_precision 12");
        hid_t type = make_enum_type(base, 0, names, values, 2);
        const uint64_t data[] = {5};
        write_dataset(file, "unsupported_precision_enum", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }
    {
        const char *names[] = {"Val"};
        const uint64_t values[] = {0xA5};
        hid_t base = copy_base(2, 0, 0);
        if (H5Tset_precision(base, 8) < 0) fail("H5Tset_precision 8");
        if (H5Tset_offset(base, 4) < 0) fail("H5Tset_offset 4");
        hid_t type = make_enum_type(base, 0, names, values, 1);
        const uint64_t data[] = {0xA5};
        write_dataset(file, "unsupported_offset_enum", type, 0, 0, NULL, data, 1);
        close_type(&type, base);
    }

    H5Fclose(file);
    return 0;
}
