// Runtime IL2CPP dumper for Unity games on Android (arm64).
// Loaded into the game process, waits for the IL2CPP runtime to come up,
// then writes a dump.cs-style text file using only the exported il2cpp_* API.
// No game offsets are used anywhere in this file.

#include <android/log.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr const char* kTag = "Il2CppRtDump";
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, kTag, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, kTag, __VA_ARGS__)

struct Il2CppDomain;
struct Il2CppAssembly;
struct Il2CppImage;
struct Il2CppClass;
struct Il2CppType;
struct FieldInfo;
struct MethodInfo;

// Required exports. If one is missing the dump is aborted and logged.
struct Api {
  Il2CppDomain* (*domain_get)();
  const Il2CppAssembly** (*domain_get_assemblies)(const Il2CppDomain*, size_t*);
  const Il2CppImage* (*assembly_get_image)(const Il2CppAssembly*);
  const char* (*image_get_name)(const Il2CppImage*);
  size_t (*image_get_class_count)(const Il2CppImage*);
  const Il2CppClass* (*image_get_class)(const Il2CppImage*, size_t);
  const char* (*class_get_name)(const Il2CppClass*);
  const char* (*class_get_namespace)(const Il2CppClass*);
  const Il2CppClass* (*class_get_parent)(const Il2CppClass*);
  FieldInfo* (*class_get_fields)(Il2CppClass*, void**);
  const MethodInfo* (*class_get_methods)(Il2CppClass*, void**);
  const char* (*field_get_name)(FieldInfo*);
  size_t (*field_get_offset)(FieldInfo*);
  const Il2CppType* (*field_get_type)(FieldInfo*);
  const char* (*method_get_name)(const MethodInfo*);
  uint32_t (*method_get_param_count)(const MethodInfo*);
  const Il2CppType* (*method_get_param)(const MethodInfo*, uint32_t);
  const Il2CppType* (*method_get_return_type)(const MethodInfo*);
  char* (*type_get_name)(const Il2CppType*);
  void* (*thread_attach)(Il2CppDomain*);

  // Optional exports. Output degrades gracefully without them.
  uint32_t (*method_get_flags)(const MethodInfo*, uint32_t*);
  const char* (*method_get_param_name)(const MethodInfo*, uint32_t);
  uint32_t (*type_get_attrs)(const Il2CppType*);
  const Il2CppClass* (*class_get_declaring_type)(const Il2CppClass*);
  void (*il2cpp_free_fn)(void*);
};

Api g;

constexpr uint32_t kMethodStatic = 0x0010;
constexpr uint32_t kFieldStatic = 0x0010;

template <typename T>
bool Resolve(void* lib, const char* name, T& out, bool required) {
  out = reinterpret_cast<T>(dlsym(lib, name));
  if (!out && required) LOGE("missing required export: %s", name);
  return out != nullptr || !required;
}

bool ResolveAll(void* lib) {
  bool ok = true;
  ok &= Resolve(lib, "il2cpp_domain_get", g.domain_get, true);
  ok &= Resolve(lib, "il2cpp_domain_get_assemblies", g.domain_get_assemblies, true);
  ok &= Resolve(lib, "il2cpp_assembly_get_image", g.assembly_get_image, true);
  ok &= Resolve(lib, "il2cpp_image_get_name", g.image_get_name, true);
  ok &= Resolve(lib, "il2cpp_image_get_class_count", g.image_get_class_count, true);
  ok &= Resolve(lib, "il2cpp_image_get_class", g.image_get_class, true);
  ok &= Resolve(lib, "il2cpp_class_get_name", g.class_get_name, true);
  ok &= Resolve(lib, "il2cpp_class_get_namespace", g.class_get_namespace, true);
  ok &= Resolve(lib, "il2cpp_class_get_parent", g.class_get_parent, true);
  ok &= Resolve(lib, "il2cpp_class_get_fields", g.class_get_fields, true);
  ok &= Resolve(lib, "il2cpp_class_get_methods", g.class_get_methods, true);
  ok &= Resolve(lib, "il2cpp_field_get_name", g.field_get_name, true);
  ok &= Resolve(lib, "il2cpp_field_get_offset", g.field_get_offset, true);
  ok &= Resolve(lib, "il2cpp_field_get_type", g.field_get_type, true);
  ok &= Resolve(lib, "il2cpp_method_get_name", g.method_get_name, true);
  ok &= Resolve(lib, "il2cpp_method_get_param_count", g.method_get_param_count, true);
  ok &= Resolve(lib, "il2cpp_method_get_param", g.method_get_param, true);
  ok &= Resolve(lib, "il2cpp_method_get_return_type", g.method_get_return_type, true);
  ok &= Resolve(lib, "il2cpp_type_get_name", g.type_get_name, true);
  ok &= Resolve(lib, "il2cpp_thread_attach", g.thread_attach, true);

  Resolve(lib, "il2cpp_method_get_flags", g.method_get_flags, false);
  Resolve(lib, "il2cpp_method_get_param_name", g.method_get_param_name, false);
  Resolve(lib, "il2cpp_type_get_attrs", g.type_get_attrs, false);
  Resolve(lib, "il2cpp_class_get_declaring_type", g.class_get_declaring_type, false);
  Resolve(lib, "il2cpp_free", g.il2cpp_free_fn, false);
  return ok;
}

std::string TypeName(const Il2CppType* t) {
  if (!t) return "?";
  char* raw = g.type_get_name(t);
  if (!raw) return "?";
  std::string s(raw);
  if (g.il2cpp_free_fn) g.il2cpp_free_fn(raw);
  return s;
}

std::string ReadPackageName() {
  char buf[256] = {};
  FILE* f = fopen("/proc/self/cmdline", "r");
  if (!f) return {};
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = '\0';
  return std::string(buf);
}

FILE* OpenOutput(const std::string& pkg, std::string& chosen) {
  const std::string candidates[] = {
      "/sdcard/Android/data/" + pkg + "/files",
      "/storage/emulated/0/Android/data/" + pkg + "/files",
      "/data/data/" + pkg + "/files",
      "/data/user/0/" + pkg + "/files",
  };
  for (const auto& dir : candidates) {
    mkdir(dir.c_str(), 0777);
    std::string path = dir + "/dump.cs";
    FILE* f = fopen(path.c_str(), "w");
    if (f) {
      chosen = path;
      return f;
    }
  }
  return nullptr;
}

void DumpClass(FILE* out, Il2CppClass* klass, uintptr_t* moduleBaseSeen) {
  const char* ns = g.class_get_namespace(klass);
  const char* name = g.class_get_name(klass);
  const Il2CppClass* parent = g.class_get_parent(klass);

  std::string declaring;
  if (g.class_get_declaring_type) {
    const Il2CppClass* d = g.class_get_declaring_type(klass);
    if (d) declaring = std::string(g.class_get_name(d)) + "+";
  }

  fprintf(out, "\n// Namespace: %s\n", ns ? ns : "");
  fprintf(out, "class %s%s", declaring.c_str(), name ? name : "?");
  if (parent) fprintf(out, " : %s", g.class_get_name(parent));
  fprintf(out, "\n{\n");

  fprintf(out, "\t// Fields\n");
  void* fit = nullptr;
  while (FieldInfo* field = g.class_get_fields(klass, &fit)) {
    const Il2CppType* ft = g.field_get_type(field);
    bool isStatic = g.type_get_attrs && ft && (g.type_get_attrs(ft) & kFieldStatic);
    fprintf(out, "\t%s%s %s; // 0x%zX\n", isStatic ? "static " : "",
            TypeName(ft).c_str(), g.field_get_name(field), g.field_get_offset(field));
  }

  fprintf(out, "\n\t// Methods\n");
  void* mit = nullptr;
  while (const MethodInfo* method = g.class_get_methods(klass, &mit)) {
    // MethodInfo begins with the native method pointer in every IL2CPP version
    // this dumper targets. This is an assumption, so the RVA is advisory only.
    void* fn = *reinterpret_cast<void* const*>(method);
    Dl_info info = {};
    uintptr_t rva = 0;
    bool haveRva = false;
    if (fn && dladdr(fn, &info) && info.dli_fname && strstr(info.dli_fname, "libil2cpp")) {
      rva = reinterpret_cast<uintptr_t>(fn) - reinterpret_cast<uintptr_t>(info.dli_fbase);
      haveRva = true;
      *moduleBaseSeen = reinterpret_cast<uintptr_t>(info.dli_fbase);
    }
    if (haveRva) {
      fprintf(out, "\t// RVA: 0x%lX\n", static_cast<unsigned long>(rva));
    } else {
      fprintf(out, "\t// RVA: none\n");
    }

    uint32_t iflags = 0;
    bool isStatic =
        g.method_get_flags && (g.method_get_flags(method, &iflags) & kMethodStatic);

    fprintf(out, "\t%s%s %s(", isStatic ? "static " : "",
            TypeName(g.method_get_return_type(method)).c_str(),
            g.method_get_name(method));
    const uint32_t count = g.method_get_param_count(method);
    for (uint32_t i = 0; i < count; ++i) {
      const char* pn = g.method_get_param_name ? g.method_get_param_name(method, i) : nullptr;
      fprintf(out, "%s%s %s", i ? ", " : "",
              TypeName(g.method_get_param(method, i)).c_str(), pn ? pn : "arg");
    }
    fprintf(out, ");\n");
  }
  fprintf(out, "}\n");
}

void* DumpThread(void*) {
  LOGI("dump thread started");

  // Wait for libil2cpp.so to be mapped by the game.
  void* lib = nullptr;
  for (int i = 0; i < 600 && !lib; ++i) {
    lib = dlopen("libil2cpp.so", RTLD_NOW | RTLD_NOLOAD);
    if (!lib) sleep(1);
  }
  if (!lib) {
    LOGE("libil2cpp.so never appeared");
    return nullptr;
  }
  if (!ResolveAll(lib)) {
    LOGE("aborting: required il2cpp exports missing (see above)");
    return nullptr;
  }

  // Wait for the runtime to create its domain, then let initialisation settle.
  Il2CppDomain* domain = nullptr;
  for (int i = 0; i < 600 && !domain; ++i) {
    domain = g.domain_get();
    if (!domain) sleep(1);
  }
  if (!domain) {
    LOGE("il2cpp domain never became available");
    return nullptr;
  }
  sleep(15);
  g.thread_attach(domain);

  size_t asmCount = 0;
  const Il2CppAssembly** assemblies = g.domain_get_assemblies(domain, &asmCount);
  if (!assemblies || asmCount == 0 || asmCount > 4096) {
    LOGE("implausible assembly list: ptr=%p count=%zu", static_cast<const void*>(assemblies),
         asmCount);
    return nullptr;
  }

  const std::string pkg = ReadPackageName();
  std::string chosen;
  FILE* out = OpenOutput(pkg, chosen);
  if (!out) {
    LOGE("could not open any output path for package '%s'", pkg.c_str());
    return nullptr;
  }
  LOGI("writing %s", chosen.c_str());

  fprintf(out, "// Runtime dump. Package: %s\n", pkg.c_str());
  Dl_info libInfo = {};
  if (dladdr(reinterpret_cast<void*>(g.domain_get), &libInfo) && libInfo.dli_fname) {
    struct stat st = {};
    const bool haveSize = stat(libInfo.dli_fname, &st) == 0;
    fprintf(out, "// libil2cpp: %s size=%lld\n", libInfo.dli_fname,
            haveSize ? static_cast<long long>(st.st_size) : -1LL);
  }
  fprintf(out, "// Assemblies: %zu\n", asmCount);

  uintptr_t moduleBase = 0;
  size_t classTotal = 0;
  for (size_t a = 0; a < asmCount; ++a) {
    const Il2CppImage* image = g.assembly_get_image(assemblies[a]);
    if (!image) continue;
    const char* imageName = g.image_get_name(image);
    const size_t classCount = g.image_get_class_count(image);
    if (classCount > 200000) {
      LOGE("implausible class count %zu in %s, skipping", classCount, imageName);
      continue;
    }
    fprintf(out, "\n// ===== Image: %s (%zu types) =====\n", imageName ? imageName : "?",
            classCount);
    for (size_t c = 0; c < classCount; ++c) {
      auto* klass = const_cast<Il2CppClass*>(g.image_get_class(image, c));
      if (!klass) continue;
      DumpClass(out, klass, &moduleBase);
      ++classTotal;
    }
    fflush(out);
  }
  fprintf(out, "\n// Done. Classes: %zu. libil2cpp base seen: 0x%lX\n", classTotal,
          static_cast<unsigned long>(moduleBase));
  fclose(out);
  LOGI("dump finished: %zu classes -> %s", classTotal, chosen.c_str());
  return nullptr;
}

}  // namespace

__attribute__((constructor)) static void OnLoad() {
  pthread_t th;
  if (pthread_create(&th, nullptr, DumpThread, nullptr) == 0) pthread_detach(th);
}

