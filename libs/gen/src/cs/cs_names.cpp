// === cs_names.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "cs/cs_names.h"

// lib
#include "common/util.h"

// sen
#include "sen/core/meta/custom_type.h"
#include "sen/gen/cs.h"

// std
#include <cctype>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>

namespace sen::gen::detail
{

namespace
{

// A package segment becomes a namespace segment: `terrain_server` is `TerrainServer`.
std::string csSegment(std::string_view segment)
{
  std::string result;
  bool upperNext = true;
  for (const char c: segment)
  {
    if (c == '_')
    {
      upperNext = true;
      continue;
    }
    result.push_back(upperNext ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
    upperNext = false;
  }
  return result;
}

}  // namespace

std::string csNamespace(std::string_view package, const CsOptions& opts)
{
  std::string_view rest = package;
  std::string result;
  std::size_t best = 0U;
  for (const auto& [prefix, ns]: opts.namespaces)
  {
    const bool whole = package == prefix;
    const bool under =
      package.size() > prefix.size() && package.substr(0U, prefix.size()) == prefix && package[prefix.size()] == '.';
    if ((whole || under) && prefix.size() > best)
    {
      best = prefix.size();
      result = ns;
      rest = whole ? std::string_view {} : package.substr(prefix.size() + 1U);
    }
  }
  std::size_t at = 0U;
  while (at <= rest.size() && !rest.empty())
  {
    const std::size_t dot = rest.find('.', at);
    const std::size_t end = dot == std::string_view::npos ? rest.size() : dot;
    if (!result.empty())
    {
      result.push_back('.');
    }
    result.append(csSegment(rest.substr(at, end - at)));
    if (dot == std::string_view::npos)
    {
      break;
    }
    at = dot + 1U;
  }
  return result;
}

std::string packageOf(const sen::CustomType& type)
{
  const std::string_view qual = type.getQualifiedName();
  const std::size_t dot = qual.rfind('.');
  return dot == std::string_view::npos ? std::string {} : std::string(qual.substr(0U, dot));
}

std::string csQualified(const sen::CustomType& type, const CsOptions& opts)
{
  return "global::" + csNamespace(packageOf(type), opts) + "." + std::string(type.getName());
}

std::string csMember(std::string_view name, std::string_view enclosing, const std::set<std::string>& reserved)
{
  static const std::set<std::string> inherited {"Equals", "GetHashCode", "GetType", "MemberwiseClone", "ToString"};
  std::string result = capitalize(name);
  if (result == enclosing)
  {
    result.append("Field");
  }
  else if (reserved.count(result) != 0U || inherited.count(result) != 0U)
  {
    result.append("Member");
  }
  return result;
}

std::string generatedMember(const sen::CustomType& type, const std::string& member)
{
  return type.getName() == member ? member + "Member" : member;
}

std::string csArgument(std::string_view name)
{
  static const std::set<std::string_view> keywords {
    "abstract", "as",      "base",    "bool",       "break",    "byte",     "case",      "catch",     "char",
    "checked",  "class",   "const",   "continue",   "decimal",  "default",  "delegate",  "do",        "double",
    "else",     "enum",    "event",   "explicit",   "extern",   "false",    "finally",   "fixed",     "float",
    "for",      "foreach", "goto",    "if",         "implicit", "in",       "int",       "interface", "internal",
    "is",       "lock",    "long",    "namespace",  "new",      "null",     "object",    "operator",  "out",
    "override", "params",  "private", "protected",  "public",   "readonly", "ref",       "return",    "sbyte",
    "sealed",   "short",   "sizeof",  "stackalloc", "static",   "string",   "struct",    "switch",    "this",
    "throw",    "true",    "try",     "typeof",     "uint",     "ulong",    "unchecked", "unsafe",    "ushort",
    "using",    "virtual", "void",    "volatile",   "while"};
  std::string result(name);
  if (keywords.count(name) != 0U)
  {
    result.insert(0U, "@");
  }
  else if (name == "wire")
  {
    result.append("Value");
  }
  return result;
}

std::string csParamName(const std::string& argument)
{
  return !argument.empty() && argument.front() == '@' ? argument.substr(1U) : argument;
}

std::string csDoc(std::string_view description)
{
  std::string result;
  for (const char c: collapseWhitespace(description))
  {
    switch (c)
    {
      case '&':
        result.append("&amp;");
        break;
      case '<':
        result.append("&lt;");
        break;
      case '>':
        result.append("&gt;");
        break;
      default:
        result.push_back(c);
    }
  }
  return result;
}

std::string csDocOr(std::string_view description, const std::string& otherwise)
{
  std::string doc = csDoc(description);
  return doc.empty() ? otherwise : doc;
}

}  // namespace sen::gen::detail
