#pragma once
#include <cstdint>
#include <entt/entity/registry.hpp>
#include <filesystem>
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace fr {

struct Object;
class Game;

enum class FieldType : uint8_t {
  Null = 0,
  Bool,
  Int,
  Float,
  Double,
  String,
  Enum,
  Vec2,
  Vec3,
  DVec3,
  Vec4,
  Quat,
  Color,
  Asset,
  Entity,
  Struct,
  Array,
  Map
};

const char *fieldTypeName(FieldType t);
bool parseFieldType(std::string_view name, FieldType &out);
uint64_t stableTypeId(std::string_view name);

struct ReflectValue {
  using Array = std::vector<ReflectValue>;
  using Map = std::map<std::string, ReflectValue>;
  using Storage = std::variant<std::monostate, bool, int64_t, double, std::string,
                               glm::vec2, glm::vec3, glm::dvec3, glm::vec4,
                               glm::quat, Array, Map>;

  Storage data;
  FieldType semantic = FieldType::Null; // Distinguishes Enum/Color/Asset/Entity/Struct.

  ReflectValue() = default;
  ReflectValue(std::nullptr_t) : data(std::monostate{}), semantic(FieldType::Null) {}
  ReflectValue(bool v) : data(v), semantic(FieldType::Bool) {}
  ReflectValue(int v) : data(int64_t(v)), semantic(FieldType::Int) {}
  ReflectValue(int64_t v) : data(v), semantic(FieldType::Int) {}
  ReflectValue(float v) : data(double(v)), semantic(FieldType::Float) {}
  ReflectValue(double v) : data(v), semantic(FieldType::Double) {}
  ReflectValue(std::string v, FieldType kind = FieldType::String)
      : data(std::move(v)), semantic(kind) {}
  ReflectValue(const char *v, FieldType kind = FieldType::String)
      : data(std::string(v)), semantic(kind) {}
  ReflectValue(glm::vec2 v) : data(v), semantic(FieldType::Vec2) {}
  ReflectValue(glm::vec3 v, FieldType kind = FieldType::Vec3)
      : data(v), semantic(kind) {}
  ReflectValue(glm::dvec3 v) : data(v), semantic(FieldType::DVec3) {}
  ReflectValue(glm::vec4 v, FieldType kind = FieldType::Vec4)
      : data(v), semantic(kind) {}
  ReflectValue(glm::quat v) : data(v), semantic(FieldType::Quat) {}
  ReflectValue(Array v) : data(std::move(v)), semantic(FieldType::Array) {}
  ReflectValue(Map v, FieldType kind = FieldType::Map)
      : data(std::move(v)), semantic(kind) {}

  static ReflectValue makeColor(glm::vec3 rgb) {
    return ReflectValue(rgb, FieldType::Color);
  }
  static ReflectValue makeColor(glm::vec4 rgba) {
    return ReflectValue(rgba, FieldType::Color);
  }
  static ReflectValue makeAsset(std::string path) {
    return ReflectValue(std::move(path), FieldType::Asset);
  }
  static ReflectValue makeEntity(std::string guid) {
    return ReflectValue(std::move(guid), FieldType::Entity);
  }
  static ReflectValue makeEnum(int64_t v) {
    ReflectValue out(v);
    out.semantic = FieldType::Enum;
    return out;
  }
  static ReflectValue makeEnum(std::string name) {
    return ReflectValue(std::move(name), FieldType::Enum);
  }
  static ReflectValue makeStruct(Map fields) {
    return ReflectValue(std::move(fields), FieldType::Struct);
  }

  bool isNull() const { return std::holds_alternative<std::monostate>(data); }
  bool isBool() const { return std::holds_alternative<bool>(data); }
  bool isInt() const { return std::holds_alternative<int64_t>(data); }
  bool isDouble() const { return std::holds_alternative<double>(data); }
  bool isNumber() const { return isInt() || isDouble(); }
  bool isString() const { return std::holds_alternative<std::string>(data); }
  bool isArray() const { return std::holds_alternative<Array>(data); }
  bool isMap() const { return std::holds_alternative<Map>(data); }

  double asDouble(double def = 0.0) const {
    if (auto *d = std::get_if<double>(&data))
      return *d;
    if (auto *i = std::get_if<int64_t>(&data))
      return double(*i);
    if (auto *b = std::get_if<bool>(&data))
      return *b ? 1.0 : 0.0;
    return def;
  }
  int64_t asInt(int64_t def = 0) const {
    if (auto *i = std::get_if<int64_t>(&data))
      return *i;
    if (auto *d = std::get_if<double>(&data))
      return int64_t(*d);
    if (auto *b = std::get_if<bool>(&data))
      return *b ? 1 : 0;
    return def;
  }
  bool asBool(bool def = false) const {
    if (auto *b = std::get_if<bool>(&data))
      return *b;
    if (auto *i = std::get_if<int64_t>(&data))
      return *i != 0;
    if (auto *d = std::get_if<double>(&data))
      return *d != 0.0;
    return def;
  }
  std::string asString(const std::string &def = {}) const {
    if (auto *s = std::get_if<std::string>(&data))
      return *s;
    return def;
  }

  bool operator==(const ReflectValue &o) const;
  size_t estimateBytes() const;
};

using ReflectMap = ReflectValue::Map;
using ReflectArray = ReflectValue::Array;

struct EnumOption {
  int64_t value = 0;
  std::string name;
  std::string label;
};

struct FieldDesc {
  std::string name;
  std::string label;
  std::string description;
  FieldType type = FieldType::Null;
  std::string unit;
  ReflectValue defaultValue;
  bool hasMin = false;
  double min = 0.0;
  bool hasMax = false;
  double max = 0.0;
  double step = 0.0;
  std::vector<EnumOption> enumValues;
  FieldType elementType = FieldType::Null;
  FieldType mapValueType = FieldType::Null;
  std::string structTypeName;
  std::vector<std::string> assetKinds;
  std::string componentRef;
  bool readOnly = false;
  bool editMode = true;
  bool playMode = true;
  bool required = false;
  std::string category;
  std::vector<std::string> notifySubsystems;
  std::vector<FieldDesc> fields; // Inline nested struct schema.
};

struct ReflectError {
  std::string code = "invalid_argument";
  std::string message;
  std::string field;
  explicit operator bool() const { return !message.empty(); }
};

struct ComponentTarget {
  Object *object = nullptr;
  const Object *constObject = nullptr;
  entt::registry *registry = nullptr;
  const entt::registry *constRegistry = nullptr;
  entt::entity entity = entt::null;
  Game *game = nullptr;
  std::filesystem::path projectDir;
  bool isPlayMode() const { return registry != nullptr || constRegistry != nullptr; }
  bool isReadOnly() const { return object == nullptr && registry == nullptr; }
  const Object *readObject() const { return object ? object : constObject; }
  const entt::registry *readRegistry() const {
    return registry ? registry : constRegistry;
  }
};

struct ActionContext {
  ComponentTarget target;
  std::vector<std::string> notifications;
  void notify(std::string subsystem) {
    notifications.push_back(std::move(subsystem));
  }
};

struct ActionDesc {
  std::string name;
  std::string description;
  bool editMode = true;
  bool playMode = true;
  bool undoable = true;
  std::vector<FieldDesc> params;
  std::string returns;
  std::function<bool(ActionContext &, const ReflectMap &args,
                     ReflectValue &outResult, ReflectError &err)>
      handler;
};

struct ComponentDesc {
  std::string name;
  uint64_t typeId = 0;
  std::string category;
  std::string description;
  uint32_t schemaVersion = 1;
  bool editMode = true;
  bool playMode = true;
  bool persistable = false; // Opt in to world deltas via onExport / onSpawn.
  bool implicit = false; // Always present on entities, cannot be removed.
  std::vector<std::string> dependencies;
  std::vector<std::string> notifySubsystems;
  std::vector<FieldDesc> fields;
  std::vector<ActionDesc> actions;

  std::function<bool(const ComponentTarget &)> has;
  std::function<bool(ComponentTarget &, const ReflectMap &props,
                     std::vector<std::string> &notify, ReflectError &err)>
      add;
  std::function<bool(const ComponentTarget &, ReflectMap &out,
                     ReflectError &err)>
      get;
  std::function<bool(ComponentTarget &, const ReflectMap &props,
                     std::vector<std::string> &notify, ReflectError &err)>
      set;
  std::function<bool(ComponentTarget &, std::vector<std::string> &notify,
                     ReflectError &err)>
      remove;
  std::function<bool(ComponentTarget &, std::vector<std::string> &notify,
                     ReflectError &err)>
      reset;
  std::function<bool(const ReflectMap &props, bool partial, ReflectError &err)>
      customValidate;

  // Optional Edit Mode <-> Play Mode transfer for custom registered components.
  std::function<void(const ReflectValue &data, entt::registry &reg,
                     entt::entity e)>
      onSpawn;
  std::function<bool(const entt::registry &reg, entt::entity e,
                     ReflectValue &outData)>
      onExport;

  const FieldDesc *findField(std::string_view fieldName) const;
  const ActionDesc *findAction(std::string_view actionName) const;
};

struct SystemTarget {
  void *user = nullptr;
  bool playMode = false;
  std::filesystem::path projectDir;
};

struct SystemDesc {
  std::string name;
  std::string category;
  std::string description;
  uint32_t schemaVersion = 1;
  bool editMode = true;
  bool playMode = true;
  std::vector<FieldDesc> fields;
  std::vector<ActionDesc> actions;
  std::vector<std::string> unsupported; // Explicitly documented missing ops.

  std::function<bool(SystemTarget &, ReflectMap &out, ReflectError &err)> get;
  std::function<bool(SystemTarget &, const ReflectMap &props,
                     std::vector<std::string> &notify, ReflectError &err)>
      set;
  std::function<bool(SystemTarget &, const std::string &action,
                     const ReflectMap &args, ReflectValue &outResult,
                     std::vector<std::string> &notify, ReflectError &err)>
      invoke;

  const FieldDesc *findField(std::string_view fieldName) const;
  const ActionDesc *findAction(std::string_view actionName) const;
};

class ReflectionRegistry {
public:
  static ReflectionRegistry &instance();

  void registerComponent(ComponentDesc desc);
  bool unregisterComponent(std::string_view name);
  const ComponentDesc *findComponent(std::string_view name) const;
  const ComponentDesc *findComponentById(uint64_t typeId) const;
  std::vector<const ComponentDesc *> components() const;

  void registerSystem(SystemDesc desc);
  bool unregisterSystem(std::string_view name);
  const SystemDesc *findSystem(std::string_view name) const;
  std::vector<const SystemDesc *> systems() const;

  uint64_t schemaVersionHash() const;

  // Validate properties against a component descriptor (plus custom validator).
  bool validateComponentProps(const ComponentDesc &desc,
                              const ReflectMap &props, bool partial,
                              bool isPlayMode, ReflectError &err) const;
  static bool validateFieldValue(const FieldDesc &field,
                                 const ReflectValue &value,
                                 ReflectValue &coerced, ReflectError &err);
  static bool coerceEnum(const FieldDesc &field, const ReflectValue &value,
                         int64_t &outInt, std::string &outName);
  static ReflectMap defaultProps(const ComponentDesc &desc);

  // Generic helper to bind a plain C++ component stored inside Object::extensions
  // in Edit Mode and inside entt::registry in Play Mode.
  template <class T>
  static void bindCustomStorage(ComponentDesc &desc,
                                std::function<ReflectMap(const T &)> toMap,
                                std::function<bool(T &, const ReflectMap &,
                                                   ReflectError &)>
                                    fromMap);

private:
  ReflectionRegistry() = default;
  std::map<std::string, ComponentDesc> components_;
  std::map<std::string, SystemDesc> systems_;
  uint64_t hash_ = 0;
  void recomputeHash();
};

// Convenience helper for registering dynamic/extension components that automatically
// work in Edit Mode (Object::extensions), Play Mode (entt::registry), Undo/Redo,
// .frproj serialization, Inspector, and MCP without modifying server.py or bridge.cpp.
bool readExtensionMap(const Object &o, const std::string &compName,
                      ReflectMap &out);
void writeExtensionMap(Object &o, const std::string &compName,
                       const ReflectMap &data);
bool removeExtensionMap(Object &o, const std::string &compName);
bool hasExtensionMap(const Object &o, const std::string &compName);

template <class T>
inline void ReflectionRegistry::bindCustomStorage(
    ComponentDesc &desc, std::function<ReflectMap(const T &)> toMap,
    std::function<bool(T &, const ReflectMap &, ReflectError &)> fromMap) {
  const std::string compName = desc.name;
  desc.has = [compName](const ComponentTarget &t) -> bool {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null &&
                                    r->valid(t.entity))
      return r->all_of<T>(t.entity);
    if (auto *o = t.readObject())
      return hasExtensionMap(*o, compName);
    return false;
  };
  desc.add = [compName, fromMap, toMap](ComponentTarget &t,
                                        const ReflectMap &props,
                                        std::vector<std::string> &,
                                        ReflectError &err) -> bool {
    T val{};
    if (!fromMap(val, props, err))
      return false;
    if (t.registry && t.entity != entt::null && t.registry->valid(t.entity)) {
      t.registry->emplace_or_replace<T>(t.entity, std::move(val));
      return true;
    }
    if (t.object) {
      writeExtensionMap(*t.object, compName, toMap(val));
      return true;
    }
    err = {"read_only", "Target entity is read-only", ""};
    return false;
  };
  desc.get = [compName, toMap](const ComponentTarget &t, ReflectMap &out,
                               ReflectError &err) -> bool {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null &&
                                    r->valid(t.entity)) {
      if (auto *ptr = r->try_get<T>(t.entity)) {
        out = toMap(*ptr);
        return true;
      }
      err = {"not_found", "Component not present: " + compName, ""};
      return false;
    }
    if (auto *o = t.readObject()) {
      if (readExtensionMap(*o, compName, out))
        return true;
      err = {"not_found", "Component not present: " + compName, ""};
      return false;
    }
    err = {"not_found", "Invalid target", ""};
    return false;
  };
  desc.set = [compName, fromMap, toMap](ComponentTarget &t,
                                        const ReflectMap &props,
                                        std::vector<std::string> &,
                                        ReflectError &err) -> bool {
    if (t.registry && t.entity != entt::null && t.registry->valid(t.entity)) {
      auto *ptr = t.registry->try_get<T>(t.entity);
      if (!ptr) {
        err = {"not_found", "Component not present: " + compName, ""};
        return false;
      }
      T copy = *ptr;
      if (!fromMap(copy, props, err))
        return false;
      *ptr = std::move(copy);
      return true;
    }
    if (t.object) {
      ReflectMap cur;
      if (!readExtensionMap(*t.object, compName, cur)) {
        err = {"not_found", "Component not present: " + compName, ""};
        return false;
      }
      T copy{};
      if (!fromMap(copy, cur, err))
        return false;
      if (!fromMap(copy, props, err))
        return false;
      writeExtensionMap(*t.object, compName, toMap(copy));
      return true;
    }
    err = {"read_only", "Target entity is read-only", ""};
    return false;
  };
  desc.remove = [compName](ComponentTarget &t, std::vector<std::string> &,
                           ReflectError &err) -> bool {
    if (t.registry && t.entity != entt::null && t.registry->valid(t.entity)) {
      if (!t.registry->all_of<T>(t.entity)) {
        err = {"not_found", "Component not present: " + compName, ""};
        return false;
      }
      (void)t.registry->remove<T>(t.entity);
      return true;
    }
    if (t.object) {
      if (!removeExtensionMap(*t.object, compName)) {
        err = {"not_found", "Component not present: " + compName, ""};
        return false;
      }
      return true;
    }
    err = {"read_only", "Target entity is read-only", ""};
    return false;
  };
  desc.reset = [compName, toMap](ComponentTarget &t, std::vector<std::string> &,
                                 ReflectError &err) -> bool {
    T def{};
    if (t.registry && t.entity != entt::null && t.registry->valid(t.entity)) {
      if (!t.registry->all_of<T>(t.entity)) {
        err = {"not_found", "Component not present: " + compName, ""};
        return false;
      }
      t.registry->replace<T>(t.entity, std::move(def));
      return true;
    }
    if (t.object) {
      if (!hasExtensionMap(*t.object, compName)) {
        err = {"not_found", "Component not present: " + compName, ""};
        return false;
      }
      writeExtensionMap(*t.object, compName, toMap(def));
      return true;
    }
    err = {"read_only", "Target entity is read-only", ""};
    return false;
  };
  desc.onSpawn = [fromMap](const ReflectValue &data, entt::registry &reg,
                           entt::entity e) {
    if (!data.isMap())
      return;
    T val{};
    ReflectError err;
    if (fromMap(val, std::get<ReflectMap>(data.data), err))
      reg.emplace_or_replace<T>(e, std::move(val));
  };
  desc.onExport = [toMap](const entt::registry &reg, entt::entity e,
                          ReflectValue &outData) -> bool {
    if (auto *ptr = reg.try_get<T>(e)) {
      outData = ReflectValue::makeStruct(toMap(*ptr));
      return true;
    }
    return false;
  };
}

} // namespace fr
