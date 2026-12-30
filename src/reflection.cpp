#include "Reflection.hpp"
#include <algorithm>
#include <cmath>
#include <mutex>

namespace fr {
namespace {
std::mutex &registryMutex() {
  static std::mutex m;
  return m;
}
void fnvMix(uint64_t &h, std::string_view s) {
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
}
void fnvMixU64(uint64_t &h, uint64_t v) {
  for (int i = 0; i < 8; ++i) {
    h ^= (v >> (i * 8)) & 0xFFULL;
    h *= 1099511628211ULL;
  }
}
} // namespace

const char *fieldTypeName(FieldType t) {
  switch (t) {
  case FieldType::Null:
    return "null";
  case FieldType::Bool:
    return "bool";
  case FieldType::Int:
    return "int";
  case FieldType::Float:
    return "float";
  case FieldType::Double:
    return "double";
  case FieldType::String:
    return "string";
  case FieldType::Enum:
    return "enum";
  case FieldType::Vec2:
    return "vec2";
  case FieldType::Vec3:
    return "vec3";
  case FieldType::DVec3:
    return "dvec3";
  case FieldType::Vec4:
    return "vec4";
  case FieldType::Quat:
    return "quaternion";
  case FieldType::Color:
    return "color";
  case FieldType::Asset:
    return "asset";
  case FieldType::Entity:
    return "entity";
  case FieldType::Struct:
    return "struct";
  case FieldType::Array:
    return "array";
  case FieldType::Map:
    return "map";
  }
  return "null";
}

bool parseFieldType(std::string_view name, FieldType &out) {
  for (uint8_t i = 0; i <= uint8_t(FieldType::Map); ++i) {
    auto ft = FieldType(i);
    if (name == fieldTypeName(ft)) {
      out = ft;
      return true;
    }
  }
  if (name == "quat") {
    out = FieldType::Quat;
    return true;
  }
  return false;
}

uint64_t stableTypeId(std::string_view name) {
  uint64_t h = 14695981039346656037ULL;
  fnvMix(h, "fr.type:");
  fnvMix(h, name);
  return h;
}

bool ReflectValue::operator==(const ReflectValue &o) const {
  return semantic == o.semantic && data == o.data;
}

size_t ReflectValue::estimateBytes() const {
  size_t b = sizeof(ReflectValue);
  if (auto *s = std::get_if<std::string>(&data))
    b += s->size();
  else if (auto *a = std::get_if<Array>(&data)) {
    for (const auto &v : *a)
      b += v.estimateBytes();
  } else if (auto *m = std::get_if<Map>(&data)) {
    for (const auto &[k, v] : *m)
      b += k.size() + 32 + v.estimateBytes();
  }
  return b;
}

const FieldDesc *ComponentDesc::findField(std::string_view fieldName) const {
  for (const auto &f : fields)
    if (f.name == fieldName)
      return &f;
  return nullptr;
}

const ActionDesc *ComponentDesc::findAction(std::string_view actionName) const {
  for (const auto &a : actions)
    if (a.name == actionName)
      return &a;
  return nullptr;
}

const FieldDesc *SystemDesc::findField(std::string_view fieldName) const {
  for (const auto &f : fields)
    if (f.name == fieldName)
      return &f;
  return nullptr;
}

const ActionDesc *SystemDesc::findAction(std::string_view actionName) const {
  for (const auto &a : actions)
    if (a.name == actionName)
      return &a;
  return nullptr;
}

ReflectionRegistry &ReflectionRegistry::instance() {
  static ReflectionRegistry reg;
  return reg;
}

void ReflectionRegistry::recomputeHash() {
  uint64_t h = 14695981039346656037ULL;
  for (const auto &[name, c] : components_) {
    fnvMix(h, "C:");
    fnvMix(h, name);
    fnvMixU64(h, c.typeId);
    fnvMixU64(h, c.schemaVersion);
    for (const auto &f : c.fields) {
      fnvMix(h, f.name);
      fnvMixU64(h, uint64_t(f.type));
      fnvMixU64(h, f.readOnly ? 1 : 0);
    }
    for (const auto &a : c.actions) {
      fnvMix(h, "A:");
      fnvMix(h, a.name);
    }
  }
  for (const auto &[name, s] : systems_) {
    fnvMix(h, "S:");
    fnvMix(h, name);
    fnvMixU64(h, s.schemaVersion);
    for (const auto &f : s.fields) {
      fnvMix(h, f.name);
      fnvMixU64(h, uint64_t(f.type));
    }
    for (const auto &a : s.actions) {
      fnvMix(h, "SA:");
      fnvMix(h, a.name);
    }
  }
  hash_ = h;
}

void ReflectionRegistry::registerComponent(ComponentDesc desc) {
  std::lock_guard lock(registryMutex());
  if (desc.typeId == 0)
    desc.typeId = stableTypeId(desc.name);
  components_[desc.name] = std::move(desc);
  recomputeHash();
}

bool ReflectionRegistry::unregisterComponent(std::string_view name) {
  std::lock_guard lock(registryMutex());
  auto it = components_.find(std::string(name));
  if (it == components_.end())
    return false;
  components_.erase(it);
  recomputeHash();
  return true;
}

const ComponentDesc *
ReflectionRegistry::findComponent(std::string_view name) const {
  std::lock_guard lock(registryMutex());
  auto it = components_.find(std::string(name));
  return it == components_.end() ? nullptr : &it->second;
}

const ComponentDesc *
ReflectionRegistry::findComponentById(uint64_t typeId) const {
  std::lock_guard lock(registryMutex());
  for (const auto &[name, desc] : components_)
    if (desc.typeId == typeId)
      return &desc;
  return nullptr;
}

std::vector<const ComponentDesc *> ReflectionRegistry::components() const {
  std::lock_guard lock(registryMutex());
  std::vector<const ComponentDesc *> out;
  out.reserve(components_.size());
  for (const auto &[name, desc] : components_)
    out.push_back(&desc);
  return out;
}

void ReflectionRegistry::registerSystem(SystemDesc desc) {
  std::lock_guard lock(registryMutex());
  systems_[desc.name] = std::move(desc);
  recomputeHash();
}

bool ReflectionRegistry::unregisterSystem(std::string_view name) {
  std::lock_guard lock(registryMutex());
  auto it = systems_.find(std::string(name));
  if (it == systems_.end())
    return false;
  systems_.erase(it);
  recomputeHash();
  return true;
}

const SystemDesc *ReflectionRegistry::findSystem(std::string_view name) const {
  std::lock_guard lock(registryMutex());
  auto it = systems_.find(std::string(name));
  return it == systems_.end() ? nullptr : &it->second;
}

std::vector<const SystemDesc *> ReflectionRegistry::systems() const {
  std::lock_guard lock(registryMutex());
  std::vector<const SystemDesc *> out;
  out.reserve(systems_.size());
  for (const auto &[name, desc] : systems_)
    out.push_back(&desc);
  return out;
}

uint64_t ReflectionRegistry::schemaVersionHash() const {
  std::lock_guard lock(registryMutex());
  return hash_;
}

bool ReflectionRegistry::coerceEnum(const FieldDesc &field,
                                    const ReflectValue &value, int64_t &outInt,
                                    std::string &outName) {
  if (value.isString()) {
    auto s = std::get<std::string>(value.data);
    for (const auto &opt : field.enumValues) {
      if (opt.name == s || opt.label == s) {
        outInt = opt.value;
        outName = opt.name;
        return true;
      }
    }
    return false;
  }
  if (value.isInt() || value.isDouble()) {
    double dv = value.asDouble();
    if (!std::isfinite(dv) || std::floor(dv) != dv)
      return false;
    int64_t iv = int64_t(dv);
    if (field.enumValues.empty()) {
      outInt = iv;
      outName = std::to_string(iv);
      return true;
    }
    for (const auto &opt : field.enumValues) {
      if (opt.value == iv) {
        outInt = opt.value;
        outName = opt.name;
        return true;
      }
    }
    return false;
  }
  return false;
}

namespace {
bool readNumericArray(const ReflectValue &value, int expected, double *out,
                      bool allow3For4 = false, double fourthDefault = 1.0) {
  if (!value.isArray())
    return false;
  const auto &arr = std::get<ReflectArray>(value.data);
  if (int(arr.size()) == expected) {
    for (int i = 0; i < expected; ++i) {
      if (!arr[i].isNumber())
        return false;
      double d = arr[i].asDouble();
      if (!std::isfinite(d))
        return false;
      out[i] = d;
    }
    return true;
  }
  if (allow3For4 && expected == 4 && arr.size() == 3) {
    for (int i = 0; i < 3; ++i) {
      if (!arr[i].isNumber())
        return false;
      double d = arr[i].asDouble();
      if (!std::isfinite(d))
        return false;
      out[i] = d;
    }
    out[3] = fourthDefault;
    return true;
  }
  return false;
}
} // namespace

bool ReflectionRegistry::validateFieldValue(const FieldDesc &field,
                                            const ReflectValue &value,
                                            ReflectValue &coerced,
                                            ReflectError &err) {
  auto fail = [&](std::string msg, std::string code = "invalid_field") {
    err = {std::move(code), std::move(msg), field.name};
    return false;
  };
  switch (field.type) {
  case FieldType::Null:
    coerced = ReflectValue(nullptr);
    return true;
  case FieldType::Bool:
    if (!value.isBool())
      return fail("Expected boolean");
    coerced = ReflectValue(std::get<bool>(value.data));
    return true;
  case FieldType::Int: {
    if (!value.isNumber())
      return fail("Expected integer");
    double dv = value.asDouble();
    if (!std::isfinite(dv) || std::floor(dv) != dv)
      return fail("Expected finite integer");
    if (field.hasMin && dv < field.min)
      return fail("Value below minimum " + std::to_string(field.min), "out_of_range");
    if (field.hasMax && dv > field.max)
      return fail("Value above maximum " + std::to_string(field.max), "out_of_range");
    coerced = ReflectValue(int64_t(dv));
    return true;
  }
  case FieldType::Float:
  case FieldType::Double: {
    if (!value.isNumber())
      return fail("Expected number");
    double dv = value.asDouble();
    if (!std::isfinite(dv))
      return fail("Expected finite number");
    if (field.hasMin && dv < field.min)
      return fail("Value below minimum " + std::to_string(field.min), "out_of_range");
    if (field.hasMax && dv > field.max)
      return fail("Value above maximum " + std::to_string(field.max), "out_of_range");
    coerced = field.type == FieldType::Float ? ReflectValue(float(dv))
                                             : ReflectValue(dv);
    return true;
  }
  case FieldType::String:
  case FieldType::Asset:
  case FieldType::Entity:
    if (!value.isString())
      return fail(std::string("Expected ") + fieldTypeName(field.type) + " string");
    coerced = ReflectValue(std::get<std::string>(value.data), field.type);
    return true;
  case FieldType::Enum: {
    int64_t iv = 0;
    std::string nm;
    if (!coerceEnum(field, value, iv, nm))
      return fail("Invalid enum value", "invalid_enum");
    coerced = ReflectValue::makeEnum(iv);
    return true;
  }
  case FieldType::Vec2: {
    if (auto *v = std::get_if<glm::vec2>(&value.data)) {
      if (!std::isfinite(v->x) || !std::isfinite(v->y))
        return fail("Expected finite vec2");
      coerced = value;
      return true;
    }
    double buf[2]{};
    if (!readNumericArray(value, 2, buf))
      return fail("Expected vec2 [x, y]");
    coerced = ReflectValue(glm::vec2(float(buf[0]), float(buf[1])));
    return true;
  }
  case FieldType::Vec3: {
    if (auto *v = std::get_if<glm::vec3>(&value.data)) {
      if (!std::isfinite(v->x) || !std::isfinite(v->y) || !std::isfinite(v->z))
        return fail("Expected finite vec3");
      coerced = ReflectValue(*v, FieldType::Vec3);
      return true;
    }
    if (auto *v = std::get_if<glm::dvec3>(&value.data)) {
      coerced = ReflectValue(glm::vec3(float(v->x), float(v->y), float(v->z)));
      return true;
    }
    double buf[3]{};
    if (!readNumericArray(value, 3, buf))
      return fail("Expected vec3 [x, y, z]");
    coerced = ReflectValue(glm::vec3(float(buf[0]), float(buf[1]), float(buf[2])));
    return true;
  }
  case FieldType::DVec3: {
    if (auto *v = std::get_if<glm::dvec3>(&value.data)) {
      if (!std::isfinite(v->x) || !std::isfinite(v->y) || !std::isfinite(v->z))
        return fail("Expected finite dvec3");
      coerced = value;
      return true;
    }
    if (auto *v = std::get_if<glm::vec3>(&value.data)) {
      coerced = ReflectValue(glm::dvec3(v->x, v->y, v->z));
      return true;
    }
    double buf[3]{};
    if (!readNumericArray(value, 3, buf))
      return fail("Expected dvec3 [x, y, z]");
    coerced = ReflectValue(glm::dvec3(buf[0], buf[1], buf[2]));
    return true;
  }
  case FieldType::Vec4: {
    if (auto *v = std::get_if<glm::vec4>(&value.data)) {
      coerced = ReflectValue(*v, FieldType::Vec4);
      return true;
    }
    double buf[4]{};
    if (!readNumericArray(value, 4, buf))
      return fail("Expected vec4 [x, y, z, w]");
    coerced = ReflectValue(
        glm::vec4(float(buf[0]), float(buf[1]), float(buf[2]), float(buf[3])));
    return true;
  }
  case FieldType::Color: {
    if (auto *v = std::get_if<glm::vec3>(&value.data)) {
      coerced = ReflectValue::makeColor(*v);
      return true;
    }
    if (auto *v = std::get_if<glm::vec4>(&value.data)) {
      coerced = ReflectValue::makeColor(*v);
      return true;
    }
    if (value.isArray()) {
      const auto &arr = std::get<ReflectArray>(value.data);
      if (arr.size() == 3) {
        double buf[3]{};
        if (!readNumericArray(value, 3, buf))
          return fail("Expected color [r, g, b] or [r, g, b, a]");
        coerced = ReflectValue::makeColor(
            glm::vec3(float(buf[0]), float(buf[1]), float(buf[2])));
        return true;
      }
      if (arr.size() == 4) {
        double buf[4]{};
        if (!readNumericArray(value, 4, buf))
          return fail("Expected color [r, g, b] or [r, g, b, a]");
        coerced = ReflectValue::makeColor(glm::vec4(
            float(buf[0]), float(buf[1]), float(buf[2]), float(buf[3])));
        return true;
      }
    }
    return fail("Expected color [r, g, b] or [r, g, b, a]");
  }
  case FieldType::Quat: {
    if (auto *q = std::get_if<glm::quat>(&value.data)) {
      coerced = value;
      return true;
    }
    double buf[4]{};
    if (!readNumericArray(value, 4, buf))
      return fail("Expected quaternion [x, y, z, w]");
    coerced = ReflectValue(
        glm::quat(float(buf[3]), float(buf[0]), float(buf[1]), float(buf[2])));
    return true;
  }
  case FieldType::Array: {
    if (!value.isArray())
      return fail("Expected array");
    const auto &arr = std::get<ReflectArray>(value.data);
    if (field.elementType != FieldType::Null) {
      ReflectArray out;
      out.reserve(arr.size());
      FieldDesc elem;
      elem.name = field.name;
      elem.type = field.elementType;
      elem.fields = field.fields;
      for (const auto &item : arr) {
        ReflectValue cv;
        if (!validateFieldValue(elem, item, cv, err))
          return false;
        out.push_back(std::move(cv));
      }
      coerced = ReflectValue(std::move(out));
    } else {
      coerced = value;
    }
    return true;
  }
  case FieldType::Map: {
    if (!value.isMap())
      return fail("Expected map object");
    const auto &m = std::get<ReflectMap>(value.data);
    if (field.mapValueType != FieldType::Null) {
      ReflectMap out;
      FieldDesc vdesc;
      vdesc.name = field.name;
      vdesc.type = field.mapValueType;
      for (const auto &[k, v] : m) {
        ReflectValue cv;
        if (!validateFieldValue(vdesc, v, cv, err))
          return false;
        out[k] = std::move(cv);
      }
      coerced = ReflectValue(std::move(out), FieldType::Map);
    } else {
      coerced = value;
    }
    return true;
  }
  case FieldType::Struct: {
    if (!value.isMap())
      return fail("Expected struct object");
    const auto &m = std::get<ReflectMap>(value.data);
    if (field.fields.empty()) {
      coerced = ReflectValue::makeStruct(m);
      return true;
    }
    ReflectMap out;
    for (const auto &[k, v] : m) {
      const FieldDesc *sub = nullptr;
      for (const auto &sf : field.fields)
        if (sf.name == k) {
          sub = &sf;
          break;
        }
      if (!sub) {
        err = {"unknown_field", "Unknown struct field: " + k,
               field.name + "." + k};
        return false;
      }
      ReflectValue cv;
      if (!validateFieldValue(*sub, v, cv, err)) {
        err.field = field.name + "." + err.field;
        return false;
      }
      out[k] = std::move(cv);
    }
    coerced = ReflectValue::makeStruct(std::move(out));
    return true;
  }
  }
  return fail("Unsupported field type");
}

bool ReflectionRegistry::validateComponentProps(const ComponentDesc &desc,
                                                const ReflectMap &props,
                                                bool partial, bool isPlayMode,
                                                ReflectError &err) const {
  if (isPlayMode && !desc.playMode) {
    err = {"wrong_mode", "Component not available in Play Mode: " + desc.name, ""};
    return false;
  }
  if (!isPlayMode && !desc.editMode) {
    err = {"wrong_mode", "Component not available in Edit Mode: " + desc.name, ""};
    return false;
  }
  for (const auto &[k, v] : props) {
    const auto *f = desc.findField(k);
    if (!f) {
      err = {"unknown_field",
             "Unknown field '" + k + "' on component '" + desc.name + "'", k};
      return false;
    }
    if (f->readOnly) {
      err = {"read_only_field",
             "Field '" + k + "' is read-only on component '" + desc.name + "'",
             k};
      return false;
    }
    if (isPlayMode && !f->playMode) {
      err = {"wrong_mode", "Field '" + k + "' is not editable in Play Mode", k};
      return false;
    }
    if (!isPlayMode && !f->editMode) {
      err = {"wrong_mode", "Field '" + k + "' is not editable in Edit Mode", k};
      return false;
    }
    ReflectValue coerced;
    if (!validateFieldValue(*f, v, coerced, err))
      return false;
  }
  if (!partial) {
    for (const auto &f : desc.fields) {
      if (f.required && !props.contains(f.name)) {
        err = {"missing_field", "Required field missing: " + f.name, f.name};
        return false;
      }
    }
  }
  if (desc.customValidate)
    return desc.customValidate(props, partial, err);
  return true;
}

ReflectMap ReflectionRegistry::defaultProps(const ComponentDesc &desc) {
  ReflectMap out;
  for (const auto &f : desc.fields)
    out[f.name] = f.defaultValue;
  return out;
}

} // namespace fr
