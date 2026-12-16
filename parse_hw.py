import os, struct, re

base = "dt_extracted/base"

def read_u32_list(path):
    if not os.path.exists(path): return []
    data = open(path, "rb").read()
    return [struct.unpack(">I", data[i:i+4])[0] for i in range(0, len(data) - len(data)%4, 4)]

def read_str(path):
    if not os.path.exists(path): return ""
    return open(path, "rb").read().replace(b"\x00", b" ").decode("utf-8", errors="ignore").strip()

print("=== 1. МОДЕЛЬ И ЧИП ===")
print("Model:", read_str(f"{base}/model"))
print("Compatible:", read_str(f"{base}/compatible"))

print("\n=== 2. ОПЕРАТИВНАЯ ПАМЯТЬ (memory) ===")
for root, dirs, files in os.walk(base):
    if os.path.basename(root).startswith("memory"):
        print(root, "reg:", [hex(x) for x in read_u32_list(f"{root}/reg")])

print("\n=== 3. ЗАРЕЗЕРВИРОВАННАЯ ПАМЯТЬ (reserved-memory) ===")
res_dir = f"{base}/reserved-memory"
if os.path.exists(res_dir):
    for d in sorted(os.listdir(res_dir)):
        p = f"{res_dir}/{d}"
        if os.path.isdir(p):
            reg = read_u32_list(f"{p}/reg")
            if reg:
                print(f"{d}: {[hex(x) for x in reg]}")

print("\n=== 4. ФРЕЙМБУФЕР / ЭКРАН (cont_splash / framebuffer) ===")
for root, dirs, files in os.walk(base):
    name = os.path.basename(root)
    if any(k in name.lower() for k in ["splash", "framebuffer", "fb"]):
        print("Node:", root)
        for f in files:
            fp = f"{root}/{f}"
            vals = read_u32_list(fp)
            s = read_str(fp)
            print(f"  {f}: hex={[hex(x) for x in vals]} | str='{s}'")

print("\n=== 5. ТАЧСКРИН И ВВОД (inputs.txt) ===")
if os.path.exists("inputs.txt"):
    print(open("inputs.txt").read().strip())

print("\n=== 6. ДИСПЛЕЙ И ФРЕЙМБУФЕР ИЗ DMESG ===")
if os.path.exists("dmesg.txt"):
    for line in open("dmesg.txt", errors="ignore"):
        if re.search(r"cont_splash|simple-framebuffer|framebuffer|mdss_dsi|panel|fts|novatek|goodix|ilitek", line, re.I):
            print(line.strip())
