#pragma once
#include <Reflection.hpp>
#include <json.hpp>

namespace fr {

inline nlohmann::json reflectToJson(const ReflectValue &v) {
  using Json = nlohmann::json;
  if (auto *b = std::get_if<bool>(&v.data))
    return *b;
  if (auto *i = std::get_if<int64_t>(&v.data))
    return *i;
  if (auto *d = std::get_if<double>(&v.data))
    return *d;
  if (auto *s = std::get_if<std::string>(&v.data))
    return *s;
  if (auto *v2 = std::get_if<glm::vec2>(&v.data))
    return Json::array({v2->x, v2->y});
  if (auto *v3 = std::get_if<glm::vec3>(&v.data))
    return Json::array({v3->x, v3->y, v3->z});
  if (auto *d3 = std::get_if<glm::dvec3>(&v.data))
    return Json::array({d3->x, d3->y, d3->z});
  if (auto *v4 = std::get_if<glm::vec4>(&v.data))
    return Json::array({v4->x, v4->y, v4->z, v4->w});
  if (auto *q = std::get_if<glm::quat>(&v.data))
    return Json::array({q->x, q->y, q->z, q->w});
  if (auto *a = std::get_if<ReflectArray>(&v.data)) {
    Json out = Json::array();
    for (const auto &item : *a)
      out.push_back(reflectToJson(item));
    return out;
  }
  if (auto *m = std::get_if<ReflectMap>(&v.data)) {
    Json out = Json::object();
    for (const auto &[k, val] : *m)
      out[k] = reflectToJson(val);
    return out;
  }
  return nullptr;
}

inline nlohmann::json reflectMapToJson(const ReflectMap &m) {
  nlohmann::json out = nlohmann::json::object();
  for (const auto &[k, v] : m)
    out[k] = reflectToJson(v);
  return out;
}

inline ReflectValue jsonToReflect(const nlohmann::json &j) {
  if (j.is_null())
    return ReflectValue(nullptr);
  if (j.is_boolean())
    return ReflectValue(j.get<bool>());
  if (j.is_number_integer() || j.is_number_unsigned())
    return ReflectValue(j.get<int64_t>());
  if (j.is_number_float())
    return ReflectValue(j.get<double>());
  if (j.is_string())
    return ReflectValue(j.get<std::string>());
  if (j.is_array()) {
    ReflectArray arr;
    arr.reserve(j.size());
    for (const auto &item : j)
      arr.push_back(jsonToReflect(item));
    return ReflectValue(std::move(arr));
  }
  if (j.is_object()) {
    ReflectMap m;
    for (auto &[k, val] : j.items())
      m[k] = jsonToReflect(val);
    return ReflectValue(std::move(m), FieldType::Map);
  }
  return ReflectValue(nullptr);
}

inline ReflectMap jsonToReflectMap(const nlohmann::json &j) {
  ReflectMap out;
  if (!j.is_object())
    return out;
  for (auto &[k, v] : j.items())
    out[k] = jsonToReflect(v);
  return out;
}

inline nlohmann::json fieldDescToJson(const FieldDesc &f) {
  using Json = nlohmann::json;
  Json j = {{"name", f.name},
            {"type", fieldTypeName(f.type)},
            {"readOnly", f.readOnly},
            {"editMode", f.editMode},
            {"playMode", f.playMode}};
  if (!f.label.empty())
    j["label"] = f.label;
  if (!f.description.empty())
    j["description"] = f.description;
  if (!f.unit.empty())
    j["unit"] = f.unit;
  if (!f.category.empty())
    j["category"] = f.category;
  if (!f.defaultValue.isNull())
    j["default"] = reflectToJson(f.defaultValue);
  if (f.hasMin)
    j["min"] = f.min;
  if (f.hasMax)
    j["max"] = f.max;
  if (f.step != 0.0)
    j["step"] = f.step;
  if (f.required)
    j["required"] = true;
  if (!f.enumValues.empty()) {
    Json ev = Json::array();
    for (const auto &o : f.enumValues)
      ev.push_back({{"value", o.value}, {"name", o.name}, {"label", o.label}});
    j["enum"] = std::move(ev);
  }
  if (f.elementType != FieldType::Null)
    j["elementType"] = fieldTypeName(f.elementType);
  if (f.mapValueType != FieldType::Null)
    j["mapValueType"] = fieldTypeName(f.mapValueType);
  if (!f.structTypeName.empty())
    j["structType"] = f.structTypeName;
  if (!f.assetKinds.empty())
    j["assetKinds"] = f.assetKinds;
  if (!f.componentRef.empty())
    j["componentRef"] = f.componentRef;
  if (!f.notifySubsystems.empty())
    j["notify"] = f.notifySubsystems;
  if (!f.fields.empty()) {
    Json sub = Json::array();
    for (const auto &sf : f.fields)
      sub.push_back(fieldDescToJson(sf));
    j["fields"] = std::move(sub);
  }
  return j;
}

inline nlohmann::json actionDescToJson(const ActionDesc &a) {
  using Json = nlohmann::json;
  Json params = Json::array();
  for (const auto &p : a.params)
    params.push_back(fieldDescToJson(p));
  Json j = {{"name", a.name},
            {"description", a.description},
            {"editMode", a.editMode},
            {"playMode", a.playMode},
            {"undoable", a.undoable},
            {"params", std::move(params)}};
  if (!a.returns.empty())
    j["returns"] = a.returns;
  return j;
}

inline nlohmann::json componentDescToJson(const ComponentDesc &c,
                                          bool detailed = true) {
  using Json = nlohmann::json;
  Json j = {{"name", c.name},
            {"typeId", std::to_string(c.typeId)},
            {"category", c.category},
            {"description", c.description},
            {"schemaVersion", c.schemaVersion},
            {"editMode", c.editMode},
            {"playMode", c.playMode},
            {"persistable", c.persistable},
            {"implicit", c.implicit}};
  if (!detailed) {
    Json fnames = Json::array();
    for (const auto &f : c.fields)
      fnames.push_back(f.name);
    Json anames = Json::array();
    for (const auto &a : c.actions)
      anames.push_back(a.name);
    j["fieldNames"] = std::move(fnames);
    j["actionNames"] = std::move(anames);
    return j;
  }
  j["dependencies"] = c.dependencies;
  j["notify"] = c.notifySubsystems;
  Json fields = Json::array();
  for (const auto &f : c.fields)
    fields.push_back(fieldDescToJson(f));
  j["fields"] = std::move(fields);
  Json actions = Json::array();
  for (const auto &a : c.actions)
    actions.push_back(actionDescToJson(a));
  j["actions"] = std::move(actions);
  return j;
}

inline nlohmann::json systemDescToJson(const SystemDesc &s,
                                       bool detailed = true) {
  using Json = nlohmann::json;
  Json j = {{"name", s.name},
            {"category", s.category},
            {"description", s.description},
            {"schemaVersion", s.schemaVersion},
            {"editMode", s.editMode},
            {"playMode", s.playMode}};
  if (!detailed) {
    Json fnames = Json::array();
    for (const auto &f : s.fields)
      fnames.push_back(f.name);
    Json anames = Json::array();
    for (const auto &a : s.actions)
      anames.push_back(a.name);
    j["fieldNames"] = std::move(fnames);
    j["actionNames"] = std::move(anames);
    return j;
  }
  Json fields = Json::array();
  for (const auto &f : s.fields)
    fields.push_back(fieldDescToJson(f));
  j["fields"] = std::move(fields);
  Json actions = Json::array();
  for (const auto &a : s.actions)
    actions.push_back(actionDescToJson(a));
  j["actions"] = std::move(actions);
  if (!s.unsupported.empty())
    j["unsupported"] = s.unsupported;
  return j;
}

} // namespace fr
