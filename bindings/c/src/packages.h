// === packages.h ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_PACKAGES_H
#define SEN_C_PACKAGES_H

#include "sen/c/glue.h"

// sen
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/type_registry.h"

// std
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace sen::c::impl
{

/// One class a linked package declares. The name travels with the id because the id is a hash of
/// it, and two names that hash alike would otherwise share this entry.
struct LinkedClass
{
  uint32_t classId = 0U;
  std::string qualifiedName;
  GlueMakeFn make = nullptr;  ///< null for a class the glue cannot build
  GlueStageFn stage = nullptr;
  GlueStagedFn staged = nullptr;
  GlueCurrentFn current = nullptr;
  GlueCallFn call = nullptr;
  GlueRaiseFn raise = nullptr;
  GlueOnEventFn onEvent = nullptr;
  GlueOnChangedFn onChanged = nullptr;
};

/// The class a linked package declares under this id, or nullptr for a class with no glue, whose objects take the
/// by-name path.
[[nodiscard]] const LinkedClass* findLinkedClass(uint32_t classId);

/// What a member goes through generated code for: a call of a method, or a registration for an event or a property's
/// changes.
enum class GluePath : uint8_t
{
  call,
  event,
  change
};

/// The linked class nearest to klass, klass first and then its parents depth first, that declares the member and whose
/// glue gives the path's function: the generated interface the object derives from. nullptr sends the member by name.
/// Takes the link lock once; generation is set to the value of linkGeneration the answer was read at.
[[nodiscard]] const LinkedClass* nearestLinked(const sen::ClassType& klass,
                                               uint32_t memberId,
                                               GluePath path,
                                               uint64_t* generation);

/// Moves with every package linked, which can change what nearestLinked answers. Reads no lock.
[[nodiscard]] uint64_t linkGeneration() noexcept;

/// One owner's answers from nearestLinked, by class, member and path, each kept until a package is linked: a call or a
/// registration takes the link lock and walks the classes only for a member it has not met. The owner's runner alone
/// uses it.
class LinkedPaths final
{
public:
  [[nodiscard]] const LinkedClass* find(const sen::ConstTypeHandle<sen::ClassType>& klass,
                                        uint32_t memberId,
                                        GluePath path);

private:
  struct Key
  {
    const sen::ClassType* klass;
    uint32_t memberId;
    GluePath path;

    friend bool operator==(const Key& lhs, const Key& rhs) noexcept
    {
      return lhs.klass == rhs.klass && lhs.memberId == rhs.memberId && lhs.path == rhs.path;
    }
  };

  struct KeyHash
  {
    [[nodiscard]] std::size_t operator()(const Key& key) const noexcept;
  };

  /// The class is held so its address, the key, is not reused while the answer is kept.
  struct Answer
  {
    sen::ConstTypeHandle<sen::ClassType> klass;
    const LinkedClass* linked;
    uint64_t generation;
  };

  std::unordered_map<Key, Answer, KeyHash> answers_;
};

/// Adds every type the linked packages recorded into a kernel's registry, with the instance maker
/// where one was given, and keeps the registry for a package linked while that kernel runs. Called
/// once per kernel, at the first preload of a component this library adds.
void addLinkedTypesTo(sen::CustomTypeRegistry& registry);

/// Drops the registry kept above, once the kernel's run has returned and no component can link.
void forgetRunningRegistry();

/// The class a linked package declares under this id, as its own type list holds it, and that package's name.
[[nodiscard]] std::optional<sen::ConstTypeHandle<sen::ClassType>> linkedClassType(uint32_t classId,
                                                                                  std::string* package);

/// Whether a linked package's own type list holds a type of this qualified name.
[[nodiscard]] bool linkedTypeNamed(const std::string& qualifiedName);

/// Whether a kernel holds the linked types, from its first component's preload until its run returns.
[[nodiscard]] bool linkedTypesAreInAKernel();

/// How many packages are linked in this process; none in a fresh one.
[[nodiscard]] std::size_t linkedPackageCount();

}  // namespace sen::c::impl

#endif  // SEN_C_PACKAGES_H
