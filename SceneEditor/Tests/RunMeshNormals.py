"""离屏比较内置立方体、OBJ 和 glTF 的法线效果。"""

from argparse import ArgumentParser
from base64 import b64decode, b64encode
from json import dumps, loads
from math import radians
from pathlib import Path
from struct import iter_unpack, pack
from subprocess import run

from RunLighting import MIN_CHANGED_PIXELS, RASTER, RAYS, changed, pixels


SCENE = """version: 1
ray_bounces: 5
camera:
  from: [4, 3.4, 6.9]
  to: [0, 0.9, 0]
  up: [0, 1, 0]
  fov: 52
light:
  position: [-6, 9, 6]
  intensity: [1, 1, 1]
environment:
  enabled: false
objects:
  - type: plane
    size: [22, 22]
    color: [0.55, 0.56, 0.62]
    specular: 0
  - type: sphere
    color: [0.75, 0.23, 0.05]
    transform: {position: [1.25, 1, -2.2]}
"""

# 允许面接缝附近的舍入差异。
CHANNEL_TOLERANCE = 2
PIXEL_FRACTION = 0.005
GLASS_IOR = 1.52


def test_sign(index, invert):
    # 只翻转部分顶点，避免光栅的双面着色抵消整面的翻转。
    return -1 if invert and index % 2 == 0 else 1


def obj_normals(source, output, invert):
    lines = []
    index = 0
    for line in source.read_text(encoding="utf-8").splitlines():
        if line.startswith("f "):
            # 顶点与法线保持相同索引，分别测试正向和反向着色法线。
            points = [int(index) for index in line.split()[1:]]
            lines.append("f " + " ".join(f"{index}//{index}" for index in points))
            continue
        lines.append(line)
        if line.startswith("v "):
            x, y, z = map(float, line.split()[1:])
            sign = test_sign(index, invert)
            lines.append(f"vn {sign * x} {sign * y} {sign * z}")
            index += 1
    output.write_text("\n".join(lines) + "\n", encoding="utf-8")


def gltf_normals(source, output, invert, mirror=False):
    # 示例缓冲区的位置通道为紧密排列的 VEC3 float。
    model = loads(source.read_text(encoding="utf-8"))
    buffer = model["buffers"][0]
    data = bytearray(b64decode(buffer["uri"].split(",", 1)[1]))
    accessors, views = model["accessors"], model["bufferViews"]
    for primitive in model["meshes"][0]["primitives"]:
        accessor = accessors[primitive["attributes"]["POSITION"]]
        view = views[accessor["bufferView"]]
        start = view["byteOffset"]
        positions = data[start:start + view["byteLength"]]
        normals = b"".join(pack("<fff", *(test_sign(index, invert) * value for value in xyz))
                           for index, xyz in enumerate(iter_unpack("<fff", positions)))
        primitive["attributes"]["NORMAL"] = len(accessors)
        accessors.append({"bufferView": len(views), "componentType": accessor["componentType"],
                          "count": accessor["count"], "type": accessor["type"]})
        views.append({"buffer": 0, "byteOffset": len(data), "byteLength": len(normals)})
        data.extend(normals)
    if mirror:
        model["nodes"][1]["scale"] = [-1, 1, 1]
    buffer["byteLength"] = len(data)
    buffer["uri"] = "data:application/octet-stream;base64," + b64encode(data).decode("ascii")
    output.write_text(dumps(model), encoding="utf-8")


def compare(render, reference, candidate):
    a, b = pixels(reference), pixels(candidate)
    assert len(a) == len(b) and len(a) > 0
    changed = sum(any(abs(a[i + j] - b[i + j]) > CHANNEL_TOLERANCE for j in range(3))
                  for i in range(0, len(a), 3))
    print(f"{render} {candidate.stem}: {changed} pixels differ", flush=True)
    if changed > (len(a) // 3) * PIXEL_FRACTION:
        raise AssertionError(f"{reference.stem} differs from {candidate.stem}")


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--paths", nargs="+", choices=RASTER + RAYS, default=RASTER + RAYS)
    parser.add_argument("--cpu", type=Path)
    args = parser.parse_args()
    editor, out = args.editor.resolve(strict=True), args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    cpu = args.cpu.resolve(strict=True) if args.cpu else None
    assets = Path(__file__).resolve().parents[1] / "models"
    obj, gltf = assets / "cube.obj", assets / "cube.gltf"
    (out / "cube.mtl").write_bytes((assets / "cube.mtl").read_bytes())
    obj_out = out / "obj-normals-outward.obj"
    obj_in = out / "obj-normals-inward.obj"
    obj_normals(obj, obj_out, invert=False)
    obj_normals(obj, obj_in, invert=True)
    gltf_out = out / "gltf-normals-outward.gltf"
    gltf_in = out / "gltf-normals-inward.gltf"
    gltf_mirror = out / "gltf-mirrored.gltf"
    gltf_normals(gltf, gltf_out, invert=False)
    gltf_normals(gltf, gltf_in, invert=True)
    gltf_normals(gltf, gltf_mirror, invert=True, mirror=True)

    def render(path, name, asset=None, glass=False, reflective=1, ior=GLASS_IOR):
        kind = asset.suffix[1:] if asset else "cube"
        folder = out
        scene = SCENE
        if path == "cpu":
            folder = out / "cpu"
            folder.mkdir(exist_ok=True)
            camera = f"  horizontal_size: 320\n  vertical_size: 240\n  field_of_view: {radians(52)}"
            scene = scene.replace("  fov: 52", camera).replace(
                " {position: [1.25, 1, -2.2]}", "\n      - translate: [1.25, 1, -2.2]")
        source = f"    model: {dumps(asset.as_posix())}\n" if asset else ""
        # glTF 示例在节点中自带 0.25 的 Y 平移。
        height = 0.875 if kind == "gltf" else 1.125
        transform = (f"\n      - translate: [0, {height}, 0]" if path == "cpu"
                     else f" {{position: [0, {height}, 0]}}")
        scene += f"  - type: {kind}\n{source}    transform:{transform}\n"
        scene += "    color: [1, 1, 1]\n    metallic: 0\n    roughness: 0.04\n    pbrEnabled: true\n"
        scene += "    ambient: 0.1\n    diffuse: 0.9\n    specular: 0.9\n    shininess: 200\n"
        if glass:
            scene += f"    reflective: {reflective}\n    transparency: 1\n    refractiveIndex: {ior}\n"
        yaml = folder / f"{path}-{name}.yaml"
        ppm = yaml.with_suffix(".ppm")
        yaml.write_text(scene, encoding="utf-8")
        if path == "cpu":
            run([str(cpu), "--single-thread", str(yaml)], cwd=folder, check=True, capture_output=True)
            (folder / "pool.ppm").replace(ppm)
        else:
            run([str(editor), f"--{path}-smoke", str(ppm), str(yaml)], cwd=folder, check=True)
        return ppm

    paths = tuple(args.paths) + (("cpu",) if cpu else ())
    for path in paths:
        glass = path not in RASTER
        builtin = render(path, "builtin", glass=glass)
        obj_frame = render(path, "obj", obj, glass)
        compare(path, builtin, obj_frame)
        compare(path, builtin, render(path, "gltf", gltf, glass))
        if glass:
            compare(path, builtin, render(path, "gltf-mirrored", gltf_mirror, glass=True))
            transmitted = render(path, "transmitted", glass=True, reflective=0)
            for asset in (obj, gltf):
                compare(path, transmitted, render(path, f"transmitted-{asset.suffix[1:]}",
                                                asset, glass=True, reflective=0))
            air = render(path, "index-air", glass=True, reflective=0, ior=1.0)
            if changed(transmitted, air) < MIN_CHANGED_PIXELS:
                raise AssertionError(f"{path} index change did not affect refraction")
            continue

        compare(path, render(path, "obj-normals-outward", obj_out),
                render(path, "obj-normals-inward", obj_in))
        gltf_frame = render(path, "gltf-normals-outward", gltf_out)
        compare(path, gltf_frame, render(path, "gltf-normals-inward", gltf_in))
        compare(path, gltf_frame, render(path, "gltf-mirrored", gltf_mirror))


if __name__ == "__main__":
    main()
