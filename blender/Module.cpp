#include "libchirp-text/ChirpTextLexer.hpp"
#include "libchirp-text/ChirpTextParser.hpp"
#include <Python.h>
#include <memory>
#include <stdexcept>

namespace {
using namespace chirp::text;
struct Decref {
  void operator()(PyObject* object) const { Py_XDECREF(object); }
};
using Object = std::unique_ptr< PyObject, Decref >;

void Check(bool ok) {
  if (!ok)
    throw std::runtime_error("could not construct CHIRM document");
}
PyObject* Value(const ChirpTextValue& value);
template < class Container, class Convert >
PyObject* List(const Container& values, Convert convert) {
  Object result(PyList_New(0));
  Check(bool(result));
  for (auto& entry : values) {
    Object item(convert(entry));
    Check(item && PyList_Append(result.get(), item.get()) == 0);
  }
  return result.release();
}
PyObject* Value(const ChirpTextValue& value) {
  return std::visit(
      [](const auto& data) -> PyObject* {
        using T = std::decay_t< decltype(data) >;
        if constexpr (std::is_same_v< T, std::nullptr_t >)
          return Py_NewRef(Py_None);
        else if constexpr (std::is_same_v< T, bool >)
          return PyBool_FromLong(data);
        else if constexpr (std::is_same_v< T, s64 >)
          return PyLong_FromLongLong(data);
        else if constexpr (std::is_same_v< T, double >)
          return PyFloat_FromDouble(data);
        else if constexpr (std::is_same_v< T, std::string >)
          return PyUnicode_FromStringAndSize(data.data(), data.size());
        else
          return List(data, Value);
      },
      value.mData);
}
void Set(Object& dict, const std::string& name, PyObject* item) {
  Object owned(item);
  Check(dict && owned && PyDict_SetItemString(dict.get(), name.c_str(), owned.get()) == 0);
}
PyObject* Properties(const std::vector< ChirpTextDocument::PropertyStatement >& props) {
  Object result(PyDict_New());
  Check(bool(result));
  for (auto& prop : props)
    Set(result, prop.mName, Value(prop.mValue));
  return result.release();
}
PyObject* Parse(PyObject*, PyObject* args) {
  PyObject* arg = nullptr;
  PyObject* integers = nullptr;
  if (!PyArg_ParseTuple(args, "U|O!:parse", &arg, &PyDict_Type, &integers))
    return nullptr;
  Py_ssize_t size;
  const char* source = PyUnicode_AsUTF8AndSize(arg, &size);
  if (!source)
    return nullptr;
  try {
    std::vector< size_t > lines{0};
    for (Py_ssize_t i = 0; i < size; ++i)
      if (source[i] == '\n')
        lines.push_back(i + 1);
    auto offset = [&](const chirp::ChirpSourceLocation& loc) -> unsigned long long {
      return lines.at(loc.mLine - 1) + loc.mColumn - 1;
    };
    chirp::ChirpDiagnosticBag errors;
    ChirpTextLexer lexer(std::string(source, size));
    ChirpTextParser parser(
        lexer.tokenize(errors), [integers](std::string_view name) -> std::optional< s64 > {
          if (!integers)
            return {};
          auto* number = PyDict_GetItemString(integers, std::string(name).c_str());
          if (!number)
            return {};
          auto value = PyLong_AsLongLong(number);
          Check(!PyErr_Occurred());
          return value;
        });
    auto doc = parser.Parse(errors);
    if (errors.HasErrors()) {
      auto& error = errors.AllDiagnostics().front();
      throw std::runtime_error(std::to_string(error.mSpan.mBegin.mLine) + ": " + error.mMessage);
    }
    Object result(PyDict_New()), sections(PyDict_New()), namespaces(PyDict_New());
    Set(result, "type", PyUnicode_FromString(doc.mTypeName.c_str()));
    Set(result, "includes", List(doc.mIncludes, [](const auto& item) {
          return PyUnicode_FromString(item.mPath.c_str());
        }));
    for (auto& section : doc.mSections) {
      Object record(PyDict_New());
      Set(record, "rows",
          List(section.mRows, [](const auto& row) { return List(row.mFields, Value); }));
      Set(record, "properties", Properties(section.mProperties));
      Set(record, "span",
          Py_BuildValue("(KK)", offset(section.mSpan.mBegin), offset(section.mSpan.mEnd)));
      if (PyDict_GetItemString(sections.get(), section.mName.c_str()))
        throw std::runtime_error("duplicate section: " + section.mName);
      Set(sections, section.mName, record.release());
    }
    for (auto& block : doc.mUserData)
      Set(namespaces, block.mNamespaceName, Properties(block.mFields));
    Set(result, "sections", sections.release());
    Set(result, "namespaces", namespaces.release());
    return result.release();
  } catch (const std::exception& e) {
    if (!PyErr_Occurred())
      PyErr_SetString(PyExc_ValueError, e.what());
    return nullptr;
  }
}
PyMethodDef methods[] = {{"parse", Parse, METH_VARARGS, "Parse CHIRM text with libchirp-text."},
                         {}};
PyModuleDef module = {PyModuleDef_HEAD_INIT, "_chirp", nullptr, -1, methods};
} // namespace
PyMODINIT_FUNC PyInit__chirp() { return PyModule_Create(&module); }
