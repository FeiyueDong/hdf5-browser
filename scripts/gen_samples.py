#!/usr/bin/env python3
"""Generate small, reusable HDF5 verification samples.

Python/h5py is a development aid only; the application never depends on it.
Usage:
    python3 scripts/gen_samples.py               # small committed samples
    python3 scripts/gen_samples.py --large       # also generate large samples
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

import h5py
import numpy as np

ROOT = Path(__file__).resolve().parent.parent


def write_basic(path: Path) -> None:
    with h5py.File(path, "w") as f:
        f.attrs["title"] = "HDF5 示例数据"
        f.attrs["version"] = np.int32(2)
        f.attrs["scale"] = np.float64(0.5)
        f.attrs["tags"] = np.array(["sample", "测试", "hdf5"], dtype=object)

        meta = f.create_group("metadata")
        meta.attrs["name"] = "metadata"
        meta.attrs["count"] = np.int64(3)
        meta.create_dataset("name", data="示例工程")
        meta.create_dataset("rate", data=np.float64(50.0))
        meta.create_dataset("description", data="用于验证 HDF5 浏览器基础展示的样本文件。")

        nested = f.create_group("nested")
        deep = nested.create_group("deep")
        deep.create_dataset("value", data=np.int32(-42))
        deep.attrs["depth"] = np.int32(2)

        f.create_group("empty_group")

        data = f.create_group("data")
        data.create_dataset("channels", data=np.array(["A", "中文", ""], dtype=object))
        data.create_dataset(
            "response",
            data=np.array([1.0, 2.5, -3.75, 4.125], dtype=np.float64),
        )

        same_a = f.create_group("same_a")
        same_b = f.create_group("same_b")
        same_a.create_dataset("x", data=np.int32(11))
        same_b.create_dataset("x", data=np.int32(22))


def write_types(path: Path) -> None:
    with h5py.File(path, "w") as f:
        f.attrs["kind"] = "numeric"
        # Standard scalar types.
        f.create_dataset("int8_scalar", data=np.int8(-128))
        f.create_dataset("uint8_scalar", data=np.uint8(255))
        f.create_dataset("int16_scalar", data=np.int16(-32768))
        f.create_dataset("uint16_scalar", data=np.uint16(65535))
        f.create_dataset("int32_scalar", data=np.int32(-2147483648))
        f.create_dataset("uint32_scalar", data=np.uint32(4294967295))
        f.create_dataset("int64_min", data=np.int64(np.iinfo(np.int64).min))
        f.create_dataset("int64_max", data=np.int64(np.iinfo(np.int64).max))
        f.create_dataset("uint64_max", data=np.uint64(np.iinfo(np.uint64).max))
        f.create_dataset("int64_negative", data=np.int64(-9007199254740993))
        f.create_dataset("float32_scalar", data=np.float32(1.5))
        f.create_dataset("float64_scalar", data=np.float64(-0.1))
        f.create_dataset("float64_nan", data=np.float64(np.nan))
        f.create_dataset("float64_posinf", data=np.float64(np.inf))
        f.create_dataset("float64_neginf", data=np.float64(-np.inf))
        f.create_dataset("float32_neginf", data=np.float32(-np.inf))
        f.create_dataset("float64_negzero", data=np.float64(-0.0))

        # Big-endian storage (HDF5 converts to native memory types on read).
        f.create_dataset("be_int32", data=np.array([1, -2, 300000], dtype=">i4"))
        f.create_dataset("be_uint64", data=np.array([1, 2**63 + 5], dtype=">u8"))
        f.create_dataset("be_float32", data=np.array([1.25, -2.5], dtype=">f4"))
        f.create_dataset("be_float64", data=np.array([0.1, 1e300], dtype=">f8"))
        f.create_dataset("le_int32", data=np.array([-7, 8, 9], dtype="<i4"))

        # Shapes.
        f.create_dataset("array_len1", data=np.array([3.5], dtype=np.float64))
        f.create_dataset("zero_len_2d", shape=(0, 3), dtype=np.float64)
        f.create_dataset("null_dataspace", data=h5py.Empty("f4"))
        f.create_dataset("matrix_3x4", data=np.arange(12, dtype=np.int32).reshape(3, 4))
        f.create_dataset(
            "matrix_70x40",
            data=(np.arange(70 * 40, dtype=np.float64).reshape(70, 40) / 10.0),
        )
        f.create_dataset("array_1d_5000", data=np.arange(5000, dtype=np.int32))
        f.create_dataset(
            "highdim_3x4x5",
            data=np.arange(3 * 4 * 5, dtype=np.float32).reshape(3, 4, 5),
        )

        # Strings.
        f.create_dataset("utf8_scalar", data="中文 UTF-8 字符串")
        f.create_dataset("empty_string", data="")
        f.create_dataset("long_string_300", data="L" + ("long text " * 30))
        f.create_dataset("multiline_string", data="第一行\n第二行\n第三行")
        f.create_dataset(
            "json_valid",
            data='{"name":"示例","count":3,"ratio":1.50,"items":[true,null,"x"],"big":1234567890123456789}',
        )
        f.create_dataset("json_invalid", data='{"name": "示例", "count": }')
        f.create_dataset(
            "string_array_1d",
            data=np.array(["alpha", "中文", "", "delta"], dtype=object),
        )
        f.create_dataset(
            "fixed_string_array",
            data=np.array([b"abc", b"def", b"ghi"], dtype="S6"),
        )
        f.create_dataset(
            "string_array_long",
            data=np.array([("S%03d-" % i) + ("内容" * (i + 1)) for i in range(12)], dtype=object),
        )
        f.create_dataset(
            "string_matrix_2x3",
            data=np.array([["r0c0", "r0c1", "r0c2"], ["r1c0", "r1c1", "r1c2"]], dtype=object),
        )
        f.create_dataset("string_null_term", data=np.array([b"hello"], dtype="S8"))


def write_containers(path: Path) -> None:
    with h5py.File(path, "w") as f:
        f.attrs["kind"] = "containers"

        # Enum.
        enum_dtype = h5py.enum_dtype(
            {"Red": 0, "Green": 1, "Blue": 2, "Unknown": 3}, basetype="i1"
        )
        f.create_dataset("enum_scalar", data=np.int8(1), dtype=enum_dtype)
        f.create_dataset(
            "enum_array", data=np.array([0, 2, 3], dtype=np.int8), dtype=enum_dtype
        )

        # Compound.
        point_dtype = np.dtype(
            [("x", "<f4"), ("y", "<f8"), ("id", "<i4"), ("flag", "u1")]
        )
        points = np.zeros(3, dtype=point_dtype)
        points["x"] = [1.0, 2.0, 3.0]
        points["y"] = [10.5, 20.5, 30.5]
        points["id"] = [100, 200, 300]
        points["flag"] = [1, 0, 1]
        f.create_dataset("compound_points", data=points, dtype=point_dtype)
        f["compound_points"].attrs["unit"] = "m"

        nested_dtype = np.dtype([("position", point_dtype), ("label", "S8")])
        nested = np.zeros(2, dtype=nested_dtype)
        nested["position"] = points[:2]
        nested["label"] = [b"first", b"second"]
        f.create_dataset("compound_nested", data=nested)

        # Named datatypes (committed via low-level API).
        committed_compound = h5py.h5t.py_create(point_dtype)
        committed_compound.commit(f.id, b"named_compound")
        try:
            committed_int = h5py.h5t.py_create(np.dtype("i4")).copy()
            committed_int.commit(f.id, b"named_int32")
        except Exception as exc:  # pragma: no cover - depends on h5py version
            print("warning: cannot commit named_int32:", exc, file=sys.stderr)

        # H5T_ARRAY: element type itself is a 2x3 float array; dataset shape is (2,).
        array_type = h5py.h5t.py_create(np.dtype(("f4", (2, 3))))
        array_type.commit(f.id, b"named_array_type")
        space = h5py.h5s.create_simple((2,))
        dset = h5py.h5d.create(f.id, b"array_dtype_ds", array_type, space)
        dset.close()
        space.close()

        # Variable-length sequence (non-string).
        vlen_dtype = h5py.vlen_dtype(np.dtype("i4"))
        vlen_ds = f.create_dataset("vlen_sequence", shape=(3,), dtype=vlen_dtype)
        vlen_ds[0] = np.array([1, 2, 3], dtype="i4")
        vlen_ds[1] = np.array([], dtype="i4")
        vlen_ds[2] = np.array([42], dtype="i4")

        # Object references.
        ref_dtype = h5py.ref_dtype
        refs = np.array([f["/compound_points"].ref, f["/enum_array"].ref], dtype=object)
        f.create_dataset("references", data=refs, dtype=ref_dtype)

        # Complex values (storage layout depends on h5py/HDF5 version).
        f.create_dataset("complex64_array", data=np.array([1 + 2j, 3 - 4j], dtype="complex64"))

        # Datasets with attributes exercising numeric, string, array, empty.
        ds = f.create_dataset("annotated_scalar", data=np.float64(3.25))
        ds.attrs["unit"] = np.bytes_("m/s")
        ds.attrs["long_name"] = "速度"
        ds.attrs["valid"] = np.int8(1)
        ds.attrs["limits"] = np.array([0.0, 10.0], dtype=np.float64)
        ds.attrs["tags"] = np.array(["a", "b"], dtype=object)
        ds.attrs["empty_text"] = ""

        # Virtual dataset (access policy should block content reads).
        src_file = path.parent / "vds_source.h5"
        with h5py.File(src_file, "w") as sf:
            sf.create_dataset("data", data=np.arange(4, dtype=np.int32))
        layout = h5py.VirtualLayout(shape=(8,), dtype="i4")
        layout[0:4] = h5py.VirtualSource(src_file.name, "/data", shape=(4,))
        layout[4:8] = h5py.VirtualSource(src_file.name, "/data", shape=(4,))
        f.create_virtual_dataset("vds_blocked", layout)


def write_ranges(path: Path) -> None:
    """H03 range browsing samples: paging, matrix windows and N-D slices."""
    with h5py.File(path, "w") as f:
        f.attrs["kind"] = "ranges"

        # 1D paging: signed, unsigned 64-bit precision, special floats, tiny/exact pages.
        f.create_dataset(
            "paged_int32",
            data=(np.arange(2501, dtype=np.int32) - np.int32(1000)),
        )
        base_u64 = np.uint64(1 << 63)
        f.create_dataset(
            "paged_uint64",
            data=base_u64 + np.arange(2500, dtype=np.uint64) * np.uint64(7) + np.uint64(3),
        )
        f64 = np.arange(1200, dtype=np.float64) * 0.25
        f64[0] = np.nan
        f64[1] = np.inf
        f64[2] = -np.inf
        f64[3] = -0.0
        f.create_dataset("paged_float64", data=f64)
        f.create_dataset(
            "paged_single",
            data=np.array([-9007199254740993], dtype=np.int64),
        )
        f.create_dataset("paged_exact_512", data=np.arange(512, dtype=np.uint16))

        # 2D matrix windows (chunked + compressed).
        mat_f32 = np.arange(300 * 200, dtype=np.float32).reshape(300, 200)
        f.create_dataset(
            "matrix_300x200",
            data=mat_f32,
            chunks=(50, 40),
            compression="gzip",
            compression_opts=4,
        )
        rows = np.arange(150, dtype=np.float64)[:, None]
        cols = np.arange(120, dtype=np.float64)[None, :]
        mat_f64 = rows * 1000.0 + cols + 0.5
        f.create_dataset(
            "matrix_150x120_f64",
            data=mat_f64,
            chunks=(30, 25),
            compression="gzip",
            compression_opts=4,
        )

        # N-D slices.
        i3, j3, k3 = np.indices((4, 5, 6), dtype=np.int32)
        f.create_dataset("slice_3d_int32", data=i3 * 100 + j3 * 10 + k3)
        i4, j4, k4, l4 = np.indices((3, 4, 5, 6), dtype=np.float32)
        f.create_dataset(
            "slice_4d_float32",
            data=i4 * 1000 + j4 * 100 + k4 * 10 + l4,
            chunks=(2, 2, 3, 3),
            compression="gzip",
        )
        i5, j5, k5, l5, m5 = np.indices((2, 3, 4, 5, 6), dtype=np.uint16)
        f.create_dataset(
            "slice_5d_uint16",
            data=i5 * 10000 + j5 * 1000 + k5 * 100 + l5 * 10 + m5,
            chunks=(1, 2, 2, 3, 3),
            compression="gzip",
        )
        a, b, c, d = np.indices((1, 5, 1, 6), dtype=np.int32)
        f.create_dataset("slice_degenerate", data=b * 10 + d)
        f.create_dataset("slice_zero_dim", shape=(2, 0, 3), dtype=np.float32)


def write_h04_2(path: Path) -> None:
    """H04-2 multi-curve / heatmap samples."""
    with h5py.File(path, "w") as f:
        f.attrs["kind"] = "h04_2"

        # Rank=2 matrix with NaN / +Inf / -Inf for curve/heatmap special values.
        mat = np.array(
            [
                [1.0, 2.0, np.nan, 4.0],
                [np.inf, -np.inf, 6.0, 7.0],
                [8.0, 9.0, 10.0, 11.0],
            ],
            dtype=np.float32,
        )
        f.create_dataset("matrix_nan_inf_3x4_f32", data=mat)

        # Multi-row narrow peaks for multi-curve / Min-Max checks.
        peaks = np.zeros((4, 1000), dtype=np.float32)
        peaks[0, 123] = 500.0
        peaks[0, 777] = -450.0
        peaks[1, 250] = 900.0
        peaks[1, 900] = -700.0
        peaks[2, 500] = 300.0
        peaks[2, 999] = 650.0
        peaks[3, 0] = -100.0
        peaks[3, 400] = np.nan
        peaks[3, 401] = np.inf
        peaks[3, 650] = 275.0
        peaks[3, 651] = -275.0
        f.create_dataset(
            "matrix_peaks_4x1000_f32",
            data=peaks,
            chunks=(1, 200),
            compression="gzip",
        )


def write_plots(path: Path) -> None:
    """H04-1 curve view samples: small deterministic datasets for correctness."""
    with h5py.File(path, "w") as f:
        f.attrs["kind"] = "plots"

        x = np.arange(10000, dtype=np.float64)
        # 10k baseline: smooth trend plus periodic component, Float32 storage.
        small = (np.sin(x * 0.01) * 100.0 + x * 0.002).astype(np.float32)
        f.create_dataset("plot_small_10k_f32", data=small)

        f.create_dataset(
            "plot_constant_500_f64",
            data=np.full(500, 3.5, dtype=np.float64),
        )

        # Narrow peaks/spikes: coarse sampling easily misses them.
        peak = np.zeros(2000, dtype=np.float32)
        peak[123] = 1000.0
        peak[124] = -800.0
        peak[501] = 650.0
        peak[777] = -700.0
        peak[1999] = 42.0
        f.create_dataset("plot_peak_2000_f32", data=peak)

        # Abrupt step change.
        abrupt = np.where(np.arange(1000) < 500, -5, 7).astype(np.int32)
        f.create_dataset("plot_abrupt_1000_i32", data=abrupt)

        # NaN / +/-Inf values interspersed with finite data.
        nf = (np.arange(300, dtype=np.float64) * 0.5) - 30.0
        nf[10] = np.nan
        nf[20] = np.inf
        nf[21] = -np.inf
        nf[50] = np.nan
        nf[299] = np.inf
        f.create_dataset("plot_nan_inf_300_f64", data=nf)

        # Entirely non-finite range (finite_count == 0).
        all_nf = np.full(64, np.nan, dtype=np.float64)
        all_nf[7] = np.inf
        all_nf[8] = -np.inf
        all_nf[9] = np.inf
        f.create_dataset("plot_all_nonfinite_64_f64", data=all_nf)

        # Integer precision beyond double's exact integer range (2^53).
        exact = np.int64(1 << 53)
        prec = np.array(
            [exact, exact + 1, exact + 2, exact + 3, -exact - 1, -exact - 2, 0, 1],
            dtype=np.int64,
        )
        f.create_dataset("plot_int64_precision_8", data=prec)

        uprec = np.uint64(1 << 63)
        uprec_data = np.array(
            [uprec, uprec + 1, uprec + 2, uprec + 3, uprec + 4, uprec + 5],
            dtype=np.uint64,
        )
        f.create_dataset("plot_uint64_large_6", data=uprec_data)

        f.create_dataset("plot_single_point_f64", data=np.array([42.5], dtype=np.float64))

        # Chunked + compressed curve for scan/chunk tests.
        cx = np.arange(20000, dtype=np.float64)
        cy = np.cos(cx * 0.002) * 50.0 + np.sin(cx * 0.0007) * 25.0
        cy[1234] = 900.0
        cy[18000] = -950.0
        f.create_dataset(
            "plot_chunked_gzip_20k_f64",
            data=cy,
            chunks=(4096,),
            compression="gzip",
            compression_opts=4,
        )

        f.create_dataset("plot_zero_len", shape=(0,), dtype=np.float32)


def write_plots_large(outdir: Path) -> None:
    """H04-1 large performance samples (not committed; generated with --large)."""
    outdir.mkdir(parents=True, exist_ok=True)
    path = outdir / "plots_large.h5"
    with h5py.File(path, "w") as f:
        f.attrs["description"] = "H04-1 curve performance samples (not committed)"

        # 180k: typical monitoring series, contiguous Float32 with narrow peaks.
        x180 = np.arange(180_000, dtype=np.float32)
        d180 = np.sin(x180 * 0.001) * 100.0 + x180 * np.float32(0.0001)
        d180[50_000] = 500.0
        d180[123_456] = -400.0
        d180[0] = np.nan
        d180[1] = np.inf
        d180[2] = -np.inf
        f.create_dataset("plot_180k_f32", data=d180)

        # 1M: contiguous Float64.
        x1m = np.arange(1_000_000, dtype=np.float64)
        d1m = np.sin(x1m * 0.0002) * 1000.0 + np.cos(x1m * 0.000017) * 50.0
        d1m[250_000] = 5000.0
        d1m[750_000] = -4500.0
        f.create_dataset("plot_1m_f64", data=d1m)

        # 1M: chunked + gzip Float32.
        xc = np.arange(1_000_000, dtype=np.float32)
        dc = np.sin(xc * 0.0003) * 200.0
        dc[333_333] = 1500.0
        f.create_dataset(
            "plot_1m_chunked_gzip_f32",
            data=dc,
            chunks=(65536,),
            compression="gzip",
            compression_opts=1,
        )

        # 2M: contiguous Int32 with step + peaks.
        x2 = np.arange(2_000_000, dtype=np.int32)
        d2 = ((x2 % 1000) - 500).astype(np.int32)
        d2[1_000_000] = 30000
        d2[1_500_000] = -30000
        f.create_dataset("plot_2m_i32", data=d2)

        # 10M: stress test, contiguous Float32.
        x10 = np.arange(10_000_000, dtype=np.float32)
        d10 = np.sin(x10 * 0.0005) * 100.0
        d10[5_000_000] = 9000.0
        f.create_dataset("plot_10m_f32", data=d10)
    print("wrote", path)


def write_large(outdir: Path) -> None:
    outdir.mkdir(parents=True, exist_ok=True)
    path = outdir / "large.h5"
    with h5py.File(path, "w") as f:
        f.attrs["description"] = "large manual performance sample"
        f.create_dataset("large_1d_2m", data=np.arange(2_000_000, dtype=np.int32))
        f.create_dataset(
            "large_matrix_1000x1000",
            data=np.arange(1_000_000, dtype=np.float32).reshape(1000, 1000) / 100.0,
            chunks=(100, 100),
        )
        f.create_dataset(
            "large_vlen_text",
            data="".join(("line %06d 内容\n" % i) for i in range(120_000)),
        )
        f.create_dataset("large_fixed_text", data=np.bytes_(b"x" * 1_500_000))
        many = f.create_group("many_children")
        for i in range(300):
            many.create_dataset("ds_%03d" % i, data=np.int32(i))
        deep = f.create_group("deep")
        for i in range(20):
            deep = deep.create_group("level_%02d" % i)
            deep.create_dataset("value", data=np.float32(i))
    print("wrote", path)


def compile_c_sample_generator(src: Path, exe: Path) -> bool:
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if not cc:
        return False
    cmd = [cc, "-std=c11", "-O2", str(src), "-o", str(exe)]
    # Try pkg-config flags first, then plain -lhdf5.
    try:
        flags = subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "hdf5"], text=True
        ).split()
    except Exception:
        flags = ["-lhdf5"]
    try:
        subprocess.check_call(cmd + flags)
    except subprocess.CalledProcessError:
        subprocess.check_call(cmd + ["-lhdf5"])
    return True


def generate_special(samples_dir: Path) -> None:
    exe = samples_dir / "gen_special_samples"
    src = ROOT / "scripts" / "gen_special_samples.c"
    if not compile_c_sample_generator(src, exe):
        print("warning: no C compiler found; keeping existing special.h5 if present", file=sys.stderr)
        return
    target = samples_dir / "special.h5"
    subprocess.check_call([str(exe), str(target)])
    exe.unlink(missing_ok=True)


def generate_enum_samples(samples_dir: Path) -> None:
    exe = samples_dir / "gen_enum_samples"
    src = ROOT / "scripts" / "gen_enum_samples.c"
    if not compile_c_sample_generator(src, exe):
        print("warning: no C compiler found; keeping existing enums.h5 if present", file=sys.stderr)
        return
    target = samples_dir / "enums.h5"
    subprocess.check_call([str(exe), str(target)])
    exe.unlink(missing_ok=True)


def generate_compound_samples(samples_dir: Path) -> None:
    exe = samples_dir / "gen_compound_samples"
    src = ROOT / "scripts" / "gen_compound_samples.c"
    if not compile_c_sample_generator(src, exe):
        print("warning: no C compiler found; keeping existing compounds.h5 if present", file=sys.stderr)
        return
    target = samples_dir / "compounds.h5"
    subprocess.check_call([str(exe), str(target)])
    exe.unlink(missing_ok=True)


def generate_array_samples(samples_dir: Path) -> None:
    exe = samples_dir / "gen_array_samples"
    src = ROOT / "scripts" / "gen_array_samples.c"
    if not compile_c_sample_generator(src, exe):
        print("warning: no C compiler found; keeping existing arrays.h5 if present", file=sys.stderr)
        return
    target = samples_dir / "arrays.h5"
    subprocess.check_call([str(exe), str(target)])
    exe.unlink(missing_ok=True)


def generate_comprehensive_samples(samples_dir: Path) -> None:
    exe = samples_dir / "gen_comprehensive_samples"
    src = ROOT / "scripts" / "gen_comprehensive_samples.c"
    if not compile_c_sample_generator(src, exe):
        print("warning: no C compiler found; keeping existing comprehensive.h5 if present", file=sys.stderr)
        return
    target = samples_dir / "comprehensive.h5"
    subprocess.check_call([str(exe), str(target)])
    exe.unlink(missing_ok=True)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--large", action="store_true", help="also generate large samples")
    args = parser.parse_args()

    samples_dir = ROOT / "tests" / "samples"
    samples_dir.mkdir(parents=True, exist_ok=True)
    write_basic(samples_dir / "basic.h5")
    write_types(samples_dir / "types.h5")
    write_containers(samples_dir / "containers.h5")
    write_ranges(samples_dir / "ranges.h5")
    write_plots(samples_dir / "plots.h5")
    write_h04_2(samples_dir / "h04_2.h5")
    generate_special(samples_dir)
    generate_enum_samples(samples_dir)
    generate_compound_samples(samples_dir)
    generate_array_samples(samples_dir)
    generate_comprehensive_samples(samples_dir)
    if args.large:
        write_large(ROOT / "tests" / "samples-large")
        write_plots_large(ROOT / "tests" / "samples-large")
    print("samples generated in", samples_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
