#!/usr/bin/env python3
#
# [Daniel DOOM] Build the SPIR-V for the hardware renderer's Vulkan
# backend (src/i_vkgl.c) from the GLSL in the OpenGL renderers.
#
# Every shader program the renderers make with I_GL_Program() is found in
# the preprocessed C, adapted for Vulkan, compiled with glslang (relaxed
# Vulkan rules: the plain uniforms become one uniform block) and written to
# src/i_vkglshaders.h with what the backend needs to stand in for OpenGL:
# each uniform's offset in the block, each sampler's binding and each
# attribute's location.  At run time the program is found by a hash of its
# two source strings, so the C code stays as it is.
#
# Needs gcc, sdl2-config, glslangValidator and spirv-dis.  Run it after
# changing a shader:   python3 tools/gen-vkgl-shaders.py
# With --check it only says whether the header is up to date.
#

import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCES = [("src/doom/r_gl.c", "doom"), ("src/heretic/r_gl.c", "heretic"),
           ("src/hexen/r_gl.c", "hexen"), ("src/i_glvideo.c", "doom")]
OUT = os.path.join(ROOT, "src", "i_vkglshaders.h")

STRING_DEF = re.compile(r'static const char (\w+)\[\] =((?:\s*"(?:[^"\\]|\\.)*")+)\s*;')
LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
PROGRAM = re.compile(r'I_GL_Program\(\s*(\w+)\s*,\s*(\w+)\s*,')

# The constants glslang prints for each uniform's type.
GL_TYPES = {0x1404: "int", 0x1406: "float", 0x8B50: "vec2", 0x8B51: "vec3",
            0x8B52: "vec4", 0x8B53: "ivec2", 0x8B54: "ivec3", 0x8B55: "ivec4",
            0x8B5E: "sampler2D", 0x8B5C: "mat4"}


def unescape(s):
    out = []
    i = 0
    while i < len(s):
        c = s[i]
        if c == "\\":
            n = s[i + 1]
            out.append({"n": "\n", "t": "\t", '"': '"', "\\": "\\",
                        "'": "'"}.get(n, n))
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def fnv1a64(data):
    h = 0xcbf29ce484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def program_hash(vs, fs):
    return fnv1a64(vs.encode() + b"\0" + fs.encode())


def preprocess(path, game):
    cflags = subprocess.run(["sdl2-config", "--cflags"], capture_output=True,
                            text=True, check=True).stdout.split()
    return subprocess.run(["gcc", "-E", "-P"] + cflags +
                          ["-I" + os.path.join(ROOT, "src"),
                           "-I" + os.path.join(ROOT, "src", game),
                           "-I" + os.path.join(ROOT, "build"),
                           os.path.join(ROOT, path)],
                          capture_output=True, text=True, check=True).stdout


# The renderers' GLSL is OpenGL's; Vulkan differs in three ways that the
# shaders see, all fixed here so the C code needs no Vulkan cases:
#  - clip space depth runs 0..1, not -1..1 (the vertex shader converts);
#  - the backend flips the frame with a negative viewport height so it
#    keeps OpenGL's bottom-left origin, but gl_FragCoord.y still counts
#    from the top: the fragment shader gets OpenGL's value from a push
#    constant holding the frame's height.
VS_TAIL = ("\n#undef main\nvoid main() {\n    vkgl_main();\n"
           "    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n}\n")
PC_BLOCK = "layout(push_constant) uniform VkglPush { float height; } vkgl_push;\n"
FS_HEAD = ("vec4 vkgl_FragCoord() {\n"
           "    return vec4(gl_FragCoord.x, vkgl_push.height - gl_FragCoord.y,"
           " gl_FragCoord.zw);\n}\n")


def vulkan_vs(src):
    return "#version 330 core\n" + PC_BLOCK + "#define main vkgl_main\n" + src + VS_TAIL


def vulkan_fs(src):
    body = src.replace("gl_FragCoord", "vkgl_FragCoord()")
    return "#version 330 core\n" + PC_BLOCK + FS_HEAD + body


def spirv_words(path):
    data = open(path, "rb").read()
    return [int.from_bytes(data[i:i + 4], "little") for i in range(0, len(data), 4)]


def input_locations(words):
    """Names and locations of a vertex shader's inputs."""
    names, locs, inputs = {}, {}, set()
    i = 5
    while i < len(words):
        op, n = words[i] & 0xFFFF, words[i] >> 16
        if op == 5:     # OpName
            raw = b"".join(w.to_bytes(4, "little") for w in words[i + 2:i + n])
            names[words[i + 1]] = raw.split(b"\0")[0].decode()
        elif op == 71 and words[i + 2] == 30:   # OpDecorate Location
            locs[words[i + 1]] = words[i + 3]
        elif op == 59 and words[i + 3] == 1:    # OpVariable Input
            inputs.add(words[i + 2])
        i += n
    return {names[v]: locs[v] for v in inputs if v in names and v in locs}


def array_strides(path):
    """ArrayStride of each array member of the uniform block, by name."""
    dis = subprocess.run(["spirv-dis", path], capture_output=True, text=True,
                         check=True).stdout
    strides = dict(re.findall(r"OpDecorate %(\S+) ArrayStride (\d+)", dis))
    types = {}
    for m in re.finditer(r"%(\S+) = OpTypeStruct ((?:%\S+ ?)*)", dis):
        types[m.group(1)] = m.group(2).split()
    names = {}
    for m in re.finditer(r'OpMemberName %(\S+) (\d+) "(\w+)"', dis):
        names[(m.group(1), int(m.group(2)))] = m.group(3)
    out = {}
    for (struct, idx), name in names.items():
        members = types.get(struct, [])
        if idx < len(members) and members[idx].lstrip("%") in strides:
            out[name] = int(strides[members[idx].lstrip("%")])
    return out


def compile_program(tmp, vs, fs):
    vpath = os.path.join(tmp, "p.vert")
    fpath = os.path.join(tmp, "p.frag")
    open(vpath, "w").write(vulkan_vs(vs))
    open(fpath, "w").write(vulkan_fs(fs))
    for f in ("vert.spv", "frag.spv"):
        if os.path.exists(os.path.join(tmp, f)):
            os.remove(os.path.join(tmp, f))
    r = subprocess.run(["glslangValidator", "-V", "-R", "--amb", "--aml",
                        "-l", "-q", "--sdub", "vkglUB", "0", "0",
                        "--stb", "1", "--ssb", "1", vpath, fpath],
                       capture_output=True, text=True, cwd=tmp)
    if r.returncode != 0:
        sys.exit("glslang failed:\n" + r.stdout + r.stderr)
    uniforms, block_size = [], 0
    section = None
    for line in r.stdout.splitlines():
        if line.endswith("reflection:"):
            section = line
            continue
        m = re.match(r"(\w+(?:\[0\])?): offset (-?\d+), type ([0-9a-f]+), size (\d+),"
                     r" index (-?\d+), binding (-?\d+)", line)
        if not m:
            continue
        name, off, typ, size, _, binding = m.groups()
        if section == "Uniform reflection:":
            uniforms.append([name.replace("[0]", ""), int(typ, 16), int(off),
                             int(size), 0, int(binding)])
        elif section == "Uniform block reflection:" and name == "vkglUB":
            m2 = re.search(r"size (\d+)", line)
            block_size = int(m2.group(1))
    vwords = spirv_words(os.path.join(tmp, "vert.spv"))
    fwords = spirv_words(os.path.join(tmp, "frag.spv"))
    strides = array_strides(os.path.join(tmp, "frag.spv"))
    strides.update(array_strides(os.path.join(tmp, "vert.spv")))
    for u in uniforms:
        if u[3] > 1:
            u[4] = strides.get(u[0], 16)
        if u[1] not in GL_TYPES:
            sys.exit("unknown uniform type %x for %s" % (u[1], u[0]))
    for u in uniforms:
        if u[1] == 0x8B5E and u[5] < 1:
            sys.exit("sampler %s has no binding" % u[0])
    return vwords, fwords, block_size, sorted(uniforms), input_locations(vwords)


def c_words(name, words):
    lines = ["static const unsigned int %s[] = {" % name]
    for i in range(0, len(words), 8):
        lines.append("    " + ", ".join("0x%08x" % w for w in words[i:i + 8]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    programs = {}
    for path, game in SOURCES:
        text = preprocess(path, game)
        strings = {}
        for m in STRING_DEF.finditer(text):
            strings[m.group(1)] = unescape("".join(LITERAL.findall(m.group(2))))
        for vsname, fsname in PROGRAM.findall(text):
            if vsname not in strings or fsname not in strings:
                sys.exit("%s: shader %s or %s not found" % (path, vsname, fsname))
            vs, fs = strings[vsname], strings[fsname]
            h = program_hash(vs, fs)
            if h not in programs:
                programs[h] = ("%s %s+%s" % (path, vsname, fsname), vs, fs)

    out = ["// Generated by tools/gen-vkgl-shaders.py from the hardware renderer's",
           "// GLSL; do not edit.  SPIR-V for the Vulkan backend (i_vkgl.c).",
           ""]
    table = []
    with tempfile.TemporaryDirectory() as tmp:
        for n, (h, (label, vs, fs)) in enumerate(sorted(programs.items())):
            vw, fw, size, uniforms, attribs = compile_program(tmp, vs, fs)
            out.append("// %s" % label)
            out.append(c_words("vkgl_vs%d" % n, vw))
            out.append(c_words("vkgl_fs%d" % n, fw))
            out.append("static const vkgl_uniform_t vkgl_u%d[] = {" % n)
            for name, typ, off, count, stride, binding in uniforms:
                out.append('    {"%s", VKGL_%s, %d, %d, %d, %d},'
                           % (name, GL_TYPES[typ].upper(), off, count, stride,
                              binding))
            out.append("};")
            out.append("static const vkgl_attrib_t vkgl_a%d[] = {" % n)
            for name, loc in sorted(attribs.items()):
                if not name.startswith("gl_"):
                    out.append('    {"%s", %d},' % (name, loc))
            out.append('    {NULL, -1},')
            out.append("};")
            out.append("")
            table.append("    {0x%016xull, vkgl_vs%d, sizeof(vkgl_vs%d), vkgl_fs%d,"
                         " sizeof(vkgl_fs%d), %d, vkgl_u%d, %d, vkgl_a%d},"
                         % (h, n, n, n, n, size, n, len(uniforms), n))
            if "--check" not in sys.argv:
                print("%016x %-45s %3d bytes of uniforms, %d uniforms"
                      % (h, label, size, len(uniforms)))
    out.append("static const vkgl_shader_t vkgl_shaders[] = {")
    out.extend(table)
    out.append("};")
    out.append("")
    text = "\n".join(out)
    if "--check" in sys.argv:
        old = open(OUT).read() if os.path.exists(OUT) else ""
        if old != text:
            sys.exit("gen-vkgl-shaders: %s is out of date; run "
                     "tools/gen-vkgl-shaders.py" % OUT)
        print("gen-vkgl-shaders: %s is up to date" % OUT)
        return
    open(OUT, "w").write(text)
    print("wrote %s (%d programs)" % (OUT, len(programs)))


if __name__ == "__main__":
    main()
