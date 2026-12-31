"""离屏渲染光源和弹射回归。"""

from argparse import ArgumentParser
from pathlib import Path
from subprocess import run


RASTER = ("opengl-raster", "dx12-raster", "vulkan-raster")
RAYS = ("opengl-compute", "dxr", "vulkan-compute", "vulkan-rt")
MIN_CHANGED_PIXELS = 100
MIN_CHANNEL_CHANGE = 8
RENDER_WIDTH = 320
RENDER_HEIGHT = 240


def pixels(path):
    data = path.read_bytes()
    if data.startswith(b"P6\n"):
        _, _, _, rgb = data.split(b"\n", 3)
        return rgb
    if data.startswith(b"P3\n"):
        return bytes(map(int, data.split()[4:]))
    raise ValueError(f"Unsupported PPM {path}")


def center_pixel(path):
    offset = ((RENDER_HEIGHT // 2) * RENDER_WIDTH + RENDER_WIDTH // 2) * 3
    return tuple(pixels(path)[offset:offset + 3])


def changed(first, second):
    a = pixels(first)
    b = pixels(second)
    if len(a) != len(b):
        raise ValueError("Image dimensions differ")
    return sum(
        max(abs(a[i + channel] - b[i + channel]) for channel in range(3))
        >= MIN_CHANNEL_CHANGE
        for i in range(0, len(a), 3)
    )


def main():
    args = ArgumentParser(description=__doc__)
    args.add_argument("editor", type=Path)
    args.add_argument("output", type=Path)
    args.add_argument("--cpu", type=Path)
    options = args.parse_args()
    out = options.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    editor = options.editor.resolve(strict=True)
    cpu = options.cpu.resolve(strict=True) if options.cpu else None
    here = Path(__file__).resolve().parent
    lighting = (here / "Lighting.yaml").read_text(encoding="utf-8")
    mirrors = (here / "RayBounces.yaml").read_text(encoding="utf-8")

    def render(path, name, scene):
        case = out / f"{path}-{name}.yaml"
        result = case.with_suffix(".ppm")
        case.write_text(scene, encoding="utf-8")
        if path == "cpu":
            run([str(cpu), "--single-thread", str(case)], cwd=out,
                check=True, capture_output=True)
            (out / "pool.ppm").replace(result)
        else:
            run([str(editor), f"--{path}-smoke", str(result), str(case)],
                cwd=editor.parent, check=True)
        return result

    def verify(path, purpose, first, second):
        count = changed(first, second)
        print(f"{path} {purpose} {count} pixels", flush=True)
        if count < MIN_CHANGED_PIXELS:
            raise AssertionError(f"{path} {purpose} changed too few pixels")

    for path in RASTER + RAYS + (("cpu",) if cpu else ()):
        raster = path in RASTER
        for light_type in ("directional", "spot"):
            scene = lighting.replace("type: directional", f"type: {light_type}")
            lit = render(path, light_type, scene)
            if raster:
                clear = scene.replace("raster_shadows: true", "raster_shadows: false")
            else:
                clear = scene.replace("color: [0.18, 0.36, 0.72]",
                    "color: [0.18, 0.36, 0.72]\n    transparency: 1")
            no_shadow = render(path, f"{light_type}-clear", clear.replace(
                "ray_bounces: 2", "ray_bounces: 0"))
            verify(path, f"{light_type} shadow", lit, no_shadow)
            if light_type == "spot":
                away = render(path, "spot-away",
                    scene.replace("direction: [3, -6, -4]", "direction: [0, 1, 0]"))
                verify(path, "spot cone", lit, away)

        if not raster:
            depths = [render(path, f"bounce-{depth}", mirrors.replace(
                "ray_bounces: 2", f"ray_bounces: {depth}")) for depth in range(3)]
            verify(path, "first bounce", depths[0], depths[1])
            verify(path, "second bounce", depths[1], depths[2])

            # 中心射线先命中两面镜子，第二次弹射后才看见橙墙。
            red, green, blue = center_pixel(depths[2])
            if center_pixel(depths[0]) != (0, 0, 0) or center_pixel(depths[1]) != (0, 0, 0):
                raise AssertionError(f"{path} center ray reached wall before bounce 2")
            if not red > green > blue:
                raise AssertionError(f"{path} center ray missed the wall at bounce 2")


if __name__ == "__main__":
    main()
