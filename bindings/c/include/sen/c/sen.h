// === sen.h ===========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_SEN_H
#define SEN_C_SEN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

// ---------------------------------------------------------------------------------------------------------------
// Versioning
// ---------------------------------------------------------------------------------------------------------------

// The ABI version covers the function set, the structs passed by pointer, the byte layout of values, and the store's
// layout: its columns, its variable-length area and its control block. A binding works only with a library of the exact
// version it was built against, which it names to sen_abi_declare.
#define SEN_ABI_VERSION 1u

// ---------------------------------------------------------------------------------------------------------------
// Conventions
// ---------------------------------------------------------------------------------------------------------------

// Terms used below:
//   binding        code in another language, such as C#, built over this library.
//   glue           the C++ code generated for a model's package that links its classes into this library (glue.h).
//                  A linked class is one whose package's glue is linked.
//   by name        through Sen's reflection, which needs no generated code.
//   bare encoding  a value's bytes in Sen's wire encoding, with no property id or byte count added in front; a
//                  string or a sequence keeps the length its own encoding begins with.
//   runner         the thread Sen runs a component on. For an object a pipeline built, it is the pipeline's thread.
//   library's thread
//                  the thread sen_kernel_start creates to run the kernel on.
//   pipeline       the component Sen runs for a build entry of the configuration; it builds the objects it lists.
//   host           what an object reaches Sen through: its component, or, for an object a pipeline built, a host of
//                  its own, which the objects it builds share.
//   host's stop    what this library does when a host ends: a component stops, or an object a pipeline built is
//                  removed or the kernel's run ends. This library then fails what is pending and ends what the host
//                  holds.
//   store          memory this library owns that holds a subscription's values, which a binding maps once.
//   owned object   an object this library builds for a binding (see the owned objects section).
//   cycle step     what this library does in each cycle of a host, on its runner, after Sen's drain and before the
//                  host's cycle hook (cycle for a component, update for an object a pipeline built): it expires
//                  deadlines, runs completions, frees withheld calls, updates the stores and, unless the host has
//                  failed, delivers publication refusals.
//
// After a host's stop, a handle of a call, a registration, an object kept with sen_object_take_ref or an owned object
// stays valid until the binding releases it, and a source's or a subscription's until sen_component_release. For an
// object a pipeline built, the object's handle, its host's handle and the host's sources and subscriptions stay valid
// until sen_host_release; the object's handle, when the binding never took its host, until the next kernel starts.
//
// A package's link entry is sen_<package>_link(expected_token), <package> being the package's name with each byte
// other than an ASCII letter or digit replaced by '_'. From the first preload of a component this library adds until
// the kernel's run returns, the link entry returns SEN_E_STATE when the kernel lacks one of the package's types.
//
// A NULL handle, or a NULL pointer an entry needs, returns SEN_E_INVALID_ARGUMENT unless the entry names another
// status; an entry's status list may leave it out.
//
// An entry that fills a buffer sets needed to the size it needs and returns SEN_E_BUFFER_TOO_SMALL when cap is short,
// with the buffer's bytes unspecified unless the entry says more. out and needed must not be NULL, even with cap 0.
//
// A struct the binding passes begins with size, which the binding sets to the struct's sizeof in this header. Any
// other size returns SEN_E_INVALID_ARGUMENT.
//
// Ownership markers, written on every parameter they apply to. They expand to nothing.
//   SEN_GIVEN    the callee takes ownership whether or not the call succeeds, except on a failure its entry names
//   SEN_BORROWED valid until the callback returns; do not release it and do not keep it
#define SEN_GIVEN
#define SEN_BORROWED

// Truth is passed as a byte: zero is false, anything else is true.
typedef uint8_t sen_bool;

/// Every function that can fail returns one of these. Treat a value you do not recognise as a failure.
/// No C++ exception leaves this library: an entry returns SEN_E_INTERNAL for one it does not report as another status,
/// with the exception's text, or a fixed message when the exception has none.
typedef enum sen_status
{
  SEN_OK = 0,
  SEN_E_INVALID_ARGUMENT = 1,
  SEN_E_WRONG_THREAD = 2,
  SEN_E_NOT_FOUND = 3,
  /// The bytes passed in do not decode as the declared type. Nothing is applied unless the entry says otherwise. This
  /// library takes as given an enum value outside its enumerators, and, in a value read through generated code (staged,
  /// built, raised, returned, or a call's arguments where the class's glue is linked), an unknown variant key with
  /// nothing after it.
  SEN_E_TYPE_MISMATCH = 4,
  SEN_E_BUFFER_TOO_SMALL = 5,
  SEN_E_STATE = 6,
  SEN_E_NOT_OWNED = 7,
  SEN_E_UNSUPPORTED = 8,
  SEN_E_INTERNAL = 10,
  /// Sen or this library refused a value, a name or a handle; the message says why.
  SEN_E_REFUSED = 11,
  /// The handle's host has stopped (see host's stop), an owned object given to the entry was removed from its source,
  /// or the entry was called inside a user_free; the entry does nothing.
  SEN_E_DETACHED = 12,
  /// The token passed to a package's link entry is not the one its glue was generated with, the package's name is
  /// linked already under another token, or the glue was generated for another version of this library.
  SEN_E_CONTRACT_MISMATCH = 13,
  SEN_E_NO_SUCH_MEMBER = 14,
  SEN_STATUS_FORCE_I32 = 0x7fffffff
} sen_status;

// ---------------------------------------------------------------------------------------------------------------
// Limits
// ---------------------------------------------------------------------------------------------------------------

//   - On Linux this library stays mapped for the life of the process once loaded, however it is unloaded.
//   - A type that differs from the publisher's is converted as Sen's Compatibility conversions page describes. Under
//     the default relaxed mode a conversion that can lose data is only logged, and the binding is not told.
//   - A publication another process rejects is not reported. When that process already uses the name for an object
//     published no later than this one, Sen takes the object off the bus; this library still holds it as published,
//     and the object gets no unregistered hook.
//   - A package linked through its glue is missing from the kernel's package listing in the shell and in crash reports.
//   - A call that gets no answer ends only at its deadline or at its caller's host's stop. That happens to a
//     same-process call still waiting to run when its target's component stops, to a call or answer dropped at a
//     bounded queue (a best-effort one under the default policy, any one under dropOldest), and to a deferred method
//     whose component stopped with its answer held, when the caller is in another process or calls by name.
//   - A delivery of an event or change can be dropped, with a log line, when the registering host is an object a
//     pipeline built and that pipeline's incoming queue has a bound and is full. The default policy drops only a
//     delivery that is not confirmed; dropOldest drops the oldest work, whatever it is. A component this library adds
//     has no bound.
//   - Through generated code, an event or change registration made or released on an object of another component can
//     race the dispatch of that event or change, with undefined results, as a C++ one can.
//   - A store holds each property's latest value: when the owner commits twice between two updates of the store, only
//     the second value is read.
//   - Sen refuses a dynamic property of unbounded type that is not confirmed, but the check misses a struct whose
//     unbounded field comes from its parent and an attribute imported from an HLA FOM; updates of such a property can
//     travel best-effort and be lost.
//   - In a query's WHERE, a comparison on a property whose type is a sequence, an optional or a timestamp is false,
//     and NOT of it is true, with no error. With no class named, the same holds on the objects of a class that lacks a
//     member the WHERE names, for every comparison but those on name and id. A WHERE names a variant's alternative by
//     its type, so where two alternatives share a type only the first can be named.

// ---------------------------------------------------------------------------------------------------------------
// ABI handshake and errors
// ---------------------------------------------------------------------------------------------------------------

/// The version this library was built with. Any thread; callable before any other entry.
uint32_t sen_abi_version(void);

/// Declares the version the caller was built against, before any entry but sen_abi_version is used.
/// SEN_E_UNSUPPORTED when the versions differ, or on a platform whose pointers are not 64 bits.
/// Any thread.
sen_status sen_abi_declare(uint32_t built_against);

/// The message of the last failing call on this thread, or an empty string; never NULL. Read it right after the
/// failing call, before the binding makes another call on this thread, which can replace it.
const char* sen_last_error(void);

/// Sets the message a failing callback returns with, on this thread, for this library to read. A call into this library
/// that succeeds after it can clear it, so call this last before the callback returns.
void sen_set_last_error(const char* text);

/// How important a log line is, in Sen's levels. This library maps them onto the kernel's logging library, which this
/// header does not expose.
typedef enum sen_log_level
{
  SEN_LOG_WARN = 0,
  SEN_LOG_ERROR = 1,
  SEN_LOG_CRITICAL = 2,
  SEN_LOG_TRACE = 3,
  SEN_LOG_DEBUG = 4,
  SEN_LOG_INFO = 5,
  SEN_LOG_OFF = 6,
  SEN_LOG_FORCE_I32 = 0x7fffffff
} sen_log_level;

/// Writes one line, as given, to the named logger, which is created on first use as Sen's components create theirs.
/// SEN_LOG_OFF writes nothing and returns SEN_OK. SEN_E_INVALID_ARGUMENT for a level outside sen_log_level and for a
/// NULL logger or message. Any thread, at any time, including while a component loads: the entry takes no handle.
sen_status sen_log(int32_t level, const char* logger, const char* message);

/// Whether a line at that level would be written, so a caller can skip building a message that would be dropped; never
/// for SEN_LOG_OFF. Arguments and statuses as for sen_log. Any thread, at any time.
sen_status sen_log_enabled(int32_t level, const char* logger, sen_bool* out);

/// Which struct sen_abi_layout describes.
typedef enum sen_abi_struct
{
  SEN_ABI_STRUCT_UNKNOWN = 0,
  SEN_ABI_STRUCT_COMPONENT_DESC = 1,
  SEN_ABI_STRUCT_COMPONENT_HOOKS = 2,
  SEN_ABI_STRUCT_KERNEL_HOOKS = 3,
  SEN_ABI_STRUCT_STORE_VIEW = 4,
  SEN_ABI_STRUCT_STORE_SET = 5,
  SEN_ABI_STRUCT_STORE_COLUMN = 6,
  SEN_ABI_STRUCT_STORE_SLOT = 7,
  SEN_ABI_STRUCT_DEADLINE = 8,
  SEN_ABI_STRUCT_COUNTS = 9,
  SEN_ABI_STRUCT_DR_THRESHOLD = 10,
  SEN_ABI_STRUCT_DR_CONFIG = 11,
  SEN_ABI_STRUCT_STORE_CHANGE = 12,
  SEN_ABI_STRUCT_IMPL_TABLE = 13,
  SEN_ABI_STRUCT_RECORDING_SUMMARY = 14,
  SEN_ABI_STRUCT_RECORDING_ENTRY = 15,
  SEN_ABI_STRUCT_FORCE_I32 = 0x7fffffff
} sen_abi_struct;

/// How this library lays out a struct, so a binding can check its own declaration against it. out[0] is the size and
/// out[1..] the field offsets in declaration order; cap and needed count uint32_t values. SEN_E_NOT_FOUND for an
/// unknown kind. Any thread.
sen_status sen_abi_layout(sen_abi_struct kind, uint32_t* out, size_t cap, size_t* needed);

// ---------------------------------------------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------------------------------------------

/// Nanoseconds since the epoch, on the clock of whatever produced it.
typedef int64_t sen_timestamp_ns;

/// A length of time in nanoseconds.
typedef int64_t sen_duration_ns;

// ---------------------------------------------------------------------------------------------------------------
// Handles
// ---------------------------------------------------------------------------------------------------------------

// Opaque handles. Do not dereference one, and compare it only with another handle of the same kind. Each entry says
// which thread may use it and who releases it.
typedef struct sen_config_s* sen_config;
typedef struct sen_kernel_s* sen_kernel;
typedef struct sen_component_s* sen_component;
typedef struct sen_source_s* sen_source;
typedef struct sen_subscription_s* sen_subscription;
typedef struct sen_host_s* sen_host;

/// An object's identity while it exists: a random per-instance value combined with its name, so the same name
/// published again, or in a second process, has another id. Compare for equality only. Two objects can carry the same
/// id, and nothing detects it.
typedef uint32_t sen_object_id;

// ---------------------------------------------------------------------------------------------------------------
// Components: what they declare and what they implement
// ---------------------------------------------------------------------------------------------------------------

/// Frees what a void* user points to; every user_free in this header has this type. Inside it, every entry that needs
/// a runner returns SEN_E_DETACHED; an entry callable from any thread works as it does anywhere else. An entry that
/// fails never runs the user_free it was given: the user stays the caller's.
typedef void (*sen_free_fn)(void* user);

/// What the init hook returns, as Sen's PassResult for a component's init: DONE, or NOT_DONE to be called again. Any
/// value but DONE and NOT_DONE counts as sen_component_report_failure.
typedef enum sen_pass
{
  SEN_PASS_UNKNOWN = 0,
  SEN_PASS_DONE = 1,
  SEN_PASS_NOT_DONE = 2,
  SEN_PASS_FAILED = 3,
  SEN_PASS_FORCE_I32 = 0x7fffffff
} sen_pass;

/// A component hook. Return SEN_OK, or a failure after setting its reason with sen_set_last_error. From preload, load,
/// run_starting or cycle a failure counts as sen_component_report_failure; from run_ended, unload,
/// post_unload_cleanup or a kernel hook it is only logged.
typedef sen_status (*sen_hook_fn)(void* user, SEN_BORROWED sen_component component);

/// The init hook. Return SEN_PASS_NOT_DONE and write retry_after_ns to be called again later.
typedef sen_pass (*sen_init_fn)(void* user, SEN_BORROWED sen_component component, int64_t* retry_after_ns);

/// What a component declares about itself, before the kernel exists. Sen runs its cycles on a thread the kernel
/// makes. params_yaml is its parameters as a YAML map, or NULL; real_time_only keeps its loop on the wall clock under a
/// virtual-time run mode. It has no priority, affinity or stack size. The strings are copied at the call, so the
/// caller may free them once it returns. Write size with sizeof.
typedef struct sen_component_desc
{
  uint32_t size;
  uint32_t group;
  const char* name;
  const char* params_yaml;
  int64_t cycle_ns;
  sen_bool real_time_only;
  uint8_t reserved[3];
  uint32_t reserved1;
} sen_component_desc;

/// What a component implements; any hook may be NULL. The table is copied at the call, and the functions it names
/// must stay loaded until sen_component_release returns. post_unload_cleanup runs once per component at the end of the
/// kernel's shutdown, even when no earlier hook of the component ran. A start that fails before Sen preloads any
/// component, such as on a plugin Sen cannot load, has no shutdown, so no post_unload_cleanup runs. In run_ended,
/// unload and post_unload_cleanup the host's entries that need the runner return SEN_E_DETACHED, or SEN_E_STATE in
/// post_unload_cleanup when unload did not run.
typedef struct sen_component_hooks
{
  uint32_t size;
  uint32_t reserved0;
  void* user;
  sen_free_fn user_free;
  sen_hook_fn preload;
  sen_hook_fn load;
  sen_init_fn init;
  sen_hook_fn run_starting;
  sen_hook_fn cycle;
  sen_hook_fn run_ended;
  sen_hook_fn unload;
  sen_hook_fn post_unload_cleanup;
} sen_component_hooks;

/// For a runtime that must attach and detach a thread it did not create. thread_starting runs on the library's thread
/// just before the first component hook there, and thread_ending when the kernel's run on that thread has ended. A
/// kernel with no component of the binding runs neither, and an export's make then runs on that thread unattached.
/// Their component argument is NULL; only entries that take no handle, such as sen_set_last_error and sen_log, may be
/// called from either.
typedef struct sen_kernel_hooks
{
  uint32_t size;
  uint32_t reserved0;
  void* user;
  sen_free_fn user_free;
  sen_hook_fn thread_starting;
  sen_hook_fn thread_ending;
} sen_kernel_hooks;

// ---------------------------------------------------------------------------------------------------------------
// The configuration
// ---------------------------------------------------------------------------------------------------------------

// A YAML document Sen's parser cannot read ends the process, whether it comes from an entry below or from a
// component's params_yaml: Sen installs no error handler on its parser. An error Sen raises returns SEN_E_INTERNAL
// with Sen's message.

/// Reads a kernel configuration from a YAML file with Sen's loader: the plugins, the transport and the components the
/// file declares. Any thread.
sen_status sen_config_take_from_yaml_file(const char* path, sen_config* out);

/// The same from YAML held in memory. An empty string is a valid, empty configuration. Any thread.
sen_status sen_config_take_from_yaml_string(const char* yaml, sen_config* out);

/// Adds a component implemented by the binding, before the kernel exists. cycle_ns is the period of the component's
/// loop; zero runs it at 30 Hz, with the warning Sen logs for a build entry without freqHz.
/// SEN_E_REFUSED for group 0, or a NULL or empty name; SEN_E_INVALID_ARGUMENT for a negative cycle_ns, or the name of
/// a component this entry added to the same configuration. Any thread, before sen_kernel_take_new.
sen_status sen_config_add_component(sen_config config,
                                    const sen_component_desc* desc,
                                    const sen_component_hooks* hooks,
                                    sen_component* out);

/// Sets the optional thread_starting and thread_ending hooks. The struct is copied at the call; its user_free runs at
/// the join, or when the configuration or kernel holding it is released. SEN_E_STATE if set twice. Any thread, before
/// sen_kernel_take_new.
sen_status sen_config_set_kernel_hooks(sen_config config, const sen_kernel_hooks* hooks);

/// Frees a configuration that sen_kernel_take_new has not consumed. The component handles it made stay valid until
/// sen_component_release, which each one still needs. Any thread.
sen_status sen_config_release(sen_config config);

// ---------------------------------------------------------------------------------------------------------------
// The kernel
// ---------------------------------------------------------------------------------------------------------------

// sen_kernel_start, sen_kernel_join and sen_kernel_release return SEN_E_WRONG_THREAD from a component's runner, or
// from a pipeline's thread inside an object's hook or callback; join and release also return it from the library's
// thread.

/// Builds the kernel. A NULL out returns SEN_E_INVALID_ARGUMENT and leaves the configuration with the caller.
/// SEN_E_STATE while another kernel of this process has not been released. Any thread.
sen_status sen_kernel_take_new(SEN_GIVEN sen_config config, sen_kernel* out);

/// Runs the kernel on the library's thread. Returns once every component implemented by the binding has come up, at
/// once when there is none. A component has come up once its run_starting hook has returned. A start-up failure before
/// every such component has come up returns SEN_E_INTERNAL with the message, after Sen has shut down what had come up;
/// one after that moment ends the run with exit code 1. SEN_E_STATE if started twice.
sen_status sen_kernel_start(sen_kernel kernel);

/// Asks the kernel to stop and returns; the library's thread performs the shutdown. SEN_E_STATE before the kernel
/// starts and once it has stopped. Any thread, a runner included. The first stop asked through this library gives the
/// exit code, whether it came from this entry, sen_host_request_stop or a component's failure; a later one does not
/// change it. A stop that goes to Sen directly, a C++ component's own, gives the code if it reaches Sen first. A failed
/// start answers 1 whatever stop came first.
sen_status sen_kernel_request_stop(sen_kernel kernel, int32_t exit_code);

/// Waits for the library's thread to end. On SEN_OK, every component that came up has unloaded, nothing is held, and
/// every component's user_free and the kernel hooks' have run, on the waiting thread. After a failed start it returns
/// at once with exit code 1. Only one join waits: a join made meanwhile, from another thread or from a user_free or
/// completion it runs, returns SEN_E_STATE and changes nothing. A join after one that returned SEN_OK returns at once
/// with the same exit code. A waiting join that returns SEN_E_INTERNAL has freed nothing, and the next join waits in
/// its place. SEN_E_STATE if never started.
sen_status sen_kernel_join(sen_kernel kernel, int32_t* exit_code_out);

/// Frees the kernel, whether or not it started, so a later sen_kernel_take_new in this process succeeds. Component
/// handles stay valid until the caller releases each one. SEN_E_STATE after a sen_kernel_start that returned SEN_OK
/// or SEN_E_INTERNAL, until a join has returned SEN_OK. When a join and a release of one kernel are made from two
/// threads, the caller must order them.
sen_status sen_kernel_release(sen_kernel kernel);

// ---------------------------------------------------------------------------------------------------------------
// The component
// ---------------------------------------------------------------------------------------------------------------

/// Records the component's first failure and logs it. The component's cycle, run_ended, unload and
/// post_unload_cleanup hooks are then skipped; its run_starting still runs when the failure came before its run. From
/// preload, load or init it fails the start-up. It asks the kernel to stop with exit code 1, under
/// sen_kernel_request_stop's rule for the first stop. Any thread.
sen_status sen_component_report_failure(sen_component component, const char* what);

/// Frees the component handle; every handle sen_config_add_component returned needs this call. Its user_free ran at
/// the join, or runs here when no join ran. SEN_E_STATE while the configuration or kernel that owns it is alive, so
/// call it once both are gone: after sen_config_release, after a sen_kernel_take_new that consumed the configuration
/// and failed, or after sen_kernel_release. Any thread.
sen_status sen_component_release(sen_component component);

// ---------------------------------------------------------------------------------------------------------------
// The host
// ---------------------------------------------------------------------------------------------------------------

// Where Sen gives an object a pipeline built less than it gives a component, the entry says so.

/// The component as a host, valid for the component's life and never released. Any thread.
sen_status sen_component_host(sen_component component, sen_host* out);

/// Releases the host of an object a pipeline built, which the binding holds from its first sen_owned_host. Any
/// thread. After it the binding must not use the host, its object, or the host's sources, subscriptions and objects.
/// The object's hooks and the host's callbacks still run until the host's stop; from then, handles of its calls,
/// registrations and kept objects return SEN_E_DETACHED until released. The object's handle is freed at the later of
/// this call and the object's end, which comes with its kernel's end at the latest. The host itself is freed when the
/// next kernel starts or the process ends. SEN_E_INVALID_ARGUMENT for a component's host, which is never released.
sen_status sen_host_release(sen_host host);

// ---------------------------------------------------------------------------------------------------------------
// What this library holds
// ---------------------------------------------------------------------------------------------------------------

/// What this library holds for the binding, counted for the whole process: what is held can outlive the kernel it was
/// taken under. Every count but detached_handles and by_name_uses is of what is live and is zero after
/// sen_kernel_join. Write size with sizeof.
typedef struct sen_counts
{
  uint32_t size;
  uint32_t reserved0;
  /// User pointers whose user_free has not run.
  uint64_t held_users;
  uint64_t owned_objects;
  uint64_t subscriptions;
  uint64_t registrations;
  uint64_t pending_calls;
  uint64_t mapped_bytes;
  /// Handles the binding still holds of what has ended: kept objects, owned objects and registrations from their
  /// host's stop; calls once completed, or once freed when withheld; and objects a pipeline built, from their end. It
  /// falls to zero as the binding releases them, from any thread; the handle of an object a pipeline built whose host
  /// the binding never took leaves the count when the next kernel starts.
  uint64_t detached_handles;
  /// Deferred answers still waiting to be given or failed.
  uint64_t held_answers;
  /// How many calls and registrations went by name since the process started; it only grows. A request always goes by
  /// name and is not counted.
  uint64_t by_name_uses;
} sen_counts;

/// Reads the counts. Any thread, at any time.
sen_status sen_counts_read(sen_counts* out);

// ---------------------------------------------------------------------------------------------------------------
// A host's context, readable on its runner while it runs
// ---------------------------------------------------------------------------------------------------------------

// Every entry here returns SEN_E_STATE before the host runs, SEN_E_DETACHED once its run has ended, and
// SEN_E_WRONG_THREAD on any thread but its runner.

// About the kernel. A component reads them from run_starting until its loop ends, so not in run_ended. An object a
// pipeline built reads them from its registered hook through its unregistered hook.

/// Whether the kernel runs on virtual time, read from the run mode its configuration named.
sen_status sen_host_is_virtual_time(sen_host host, sen_bool* out);

/// The sessions detected so far, those this process opened included, and so the kernel's own, "local". Each name is
/// NUL-terminated, then one more NUL ends the list. Nothing is written to out when cap is short.
sen_status sen_host_sessions(sen_host host, char* out, size_t cap, size_t* needed);

/// The buses the configuration names for the kernel, for its clock under virtual time, and for the objects pipelines
/// build, without repeats and leaving out the local session. Each is "session.bus" and NUL-terminated, then one more
/// NUL ends the list, so an empty list is one NUL byte. Each address can be passed to sen_host_source_take as it is.
sen_status sen_host_configured_buses(sen_host host, char* out, size_t cap, size_t* needed);

/// The application name the configuration gave the kernel, NUL-terminated and empty when it gave none.
sen_status sen_host_app_name(sen_host host, char* out, size_t cap, size_t* needed);

/// The path passed to sen_config_take_from_yaml_file, as given and NUL-terminated; empty for a configuration from any
/// other entry.
sen_status sen_host_config_file_path(sen_host host, char* out, size_t cap, size_t* needed);

// From Sen's run API: the cycle, the stop request and what the kernel loaded. A component reads them when it reads the
// kernel's. An object a pipeline built reads them from its first update through its unregistered hook, because Sen
// gives it the run API only in update; before that they return SEN_E_STATE naming update.

/// The cycle's time: the instant every value committed in this cycle carries.
sen_status sen_host_time(sen_host host, sen_timestamp_ns* out);

/// The instant the host's runner began its run, on the clock sen_host_time reads: zero under virtual time, unless the
/// component is real-time only.
sen_status sen_host_start_time(sen_host host, sen_timestamp_ns* out);

/// The period of the host's cycles: for a component, the one its descriptor named, or the default for a
/// component that named none; for an object a pipeline built, its pipeline's. present is 1 when the host has cycles,
/// and 0 otherwise.
sen_status sen_host_target_cycle(sen_host host, sen_duration_ns* out, sen_bool* present);

/// Whether a stop has been requested, so a long-running cycle can cut its work short.
sen_status sen_host_stop_requested(sen_host host, sen_bool* out);

/// The packages that pipelines imported: a uint32 count, then that many ComponentInfo values in Sen's wire encoding.
/// The bytes are a copy of a list Sen keeps unchanged for the kernel's life.
sen_status sen_host_imported_packages(sen_host host, uint8_t* out, size_t cap, size_t* needed);

/// Every component the kernel loaded, except pipelines and the kernel's own: a uint32 count, then that many
/// ComponentInfo values in Sen's wire encoding.
sen_status sen_host_loaded_components(sen_host host, uint8_t* out, size_t cap, size_t* needed);

/// The transport protocol's version. present is 0 when no transport is installed, as in a kernel that talks only to
/// itself.
sen_status sen_host_transport_version(sen_host host, uint32_t* out, sen_bool* present);

/// Asks the kernel to stop with exit_code. Any thread; none of this section's checks apply. SEN_E_STATE whenever the
/// host's kernel is not running: before its start, once a join has returned, and once it has been released. The first
/// stop asked gives the exit code, as sen_kernel_request_stop says.
sen_status sen_host_request_stop(sen_host host, int32_t exit_code);

// ---------------------------------------------------------------------------------------------------------------
// Objects
// ---------------------------------------------------------------------------------------------------------------

/// An object present in a subscription, or an owned object. It belongs to the host whose runner may use it. A
/// handle borrowed from a subscription is valid as sen_subscription_object_borrow says, and while a registration on
/// it lasts. Once its host has stopped, a handle kept with sen_object_take_ref, or of an owned object, returns
/// SEN_E_DETACHED from every entry that needs the runner until it is released; an owned object's does so too once it
/// is removed from its source.
typedef struct sen_object_s* sen_object;

/// The host of an owned object. For an object a pipeline built, and for the objects it builds, the binding holds that
/// host from this call until sen_host_release. SEN_E_INVALID_ARGUMENT for a handle that is not an owned object;
/// SEN_E_DETACHED once the object has gone. A failure takes no hold, and a hold taken earlier still needs
/// sen_host_release. Any thread.
sen_status sen_owned_host(sen_object owned, sen_host* out);

/// One property's value as a block: the property id and the value's byte count, each a uint32, then the value's bare
/// encoding. Reads by name, for any class; the store is the way to read values every cycle. SEN_E_NO_SUCH_MEMBER for
/// an id the object's class does not declare, checked before Sen is asked. The runner.
sen_status sen_object_get(sen_object obj, uint32_t property_id, uint8_t* out, size_t cap, size_t* needed);

/// The object's id, name, class id and qualified class name, and the instant of its owner's last commit. The strings
/// are NUL-terminated. The runner.
sen_status sen_object_id_of(sen_object obj, sen_object_id* out);
sen_status sen_object_name(sen_object obj, char* out, size_t cap, size_t* needed);
sen_status sen_object_class_id(sen_object obj, uint32_t* out);
sen_status sen_object_class_name(sen_object obj, char* out, size_t cap, size_t* needed);
sen_status sen_object_last_commit(sen_object obj, sen_timestamp_ns* out);

/// The process that owns the object, as a ProcessInfo in Sen's wire encoding. SEN_E_NOT_FOUND when this process owns
/// it, for which Sen gives no ProcessInfo; SEN_E_STATE for an object a pipeline built, before its registered hook.
/// The runner.
sen_status sen_object_owner_info(sen_object obj, uint8_t* out, size_t cap, size_t* needed);

/// Keeps the object after it leaves the subscription: the handle stays valid, reads and calls still reach Sen, and a
/// call on an object that has since gone ends SEN_CALL_OBJECT_GONE, except one that still reaches its owner in another
/// process, which ends as sen_call_outcome says. kept_out is the same handle. The runner; SEN_E_UNSUPPORTED for an
/// owned object's handle. sen_object_release drops one reference taken here, from any thread; SEN_E_STATE for a handle
/// with none. A registration's hold on a handle is not such a reference.
sen_status sen_object_take_ref(sen_object obj, sen_object* kept_out);
sen_status sen_object_release(sen_object obj);

// ---------------------------------------------------------------------------------------------------------------
// Calls and requests
// ---------------------------------------------------------------------------------------------------------------

/// A call in flight. It has two owners, the caller and the completion, and is freed once both are done: the caller
/// has released it, and the completion has run or was withheld.
typedef struct sen_call_s* sen_call;

/// How a call ended. CALLER_STOPPED means the caller's host stopped before the answer. OBJECT_GONE means the object was
/// destroyed or removed before the call ran, in this process or another, or a deferred answer failed as sen_deferred
/// describes. CONNECTION_LOST means the connection to the owner's process went before the answer arrived. A request
/// whose object is gone ends REFUSED with Sen's text. A by-name call to a deferred method whose object left its source
/// before answering ends BODY_THREW.
typedef enum sen_call_outcome
{
  SEN_CALL_UNKNOWN = 0,
  SEN_CALL_OK = 1,
  SEN_CALL_BODY_THREW = 2,
  SEN_CALL_REFUSED = 3,
  SEN_CALL_OBJECT_GONE = 4,
  SEN_CALL_CONNECTION_LOST = 7,
  SEN_CALL_DEADLINE = 9,
  SEN_CALL_CALLER_STOPPED = 11,
  SEN_CALL_OUTCOME_FORCE_I32 = 0x7fffffff
} sen_call_outcome;

/// A bound this library keeps on a call: a positive duration from the call, on the clock sen_host_time reads, so in
/// virtual time under a virtual-time run mode. One given before the host has a clock, as for an object a pipeline
/// built before its first update, starts at the host's first cycle. Write size with sizeof; a timeout_ns that is not
/// positive is SEN_E_INVALID_ARGUMENT. NULL puts no bound (see Limits). A target runs calls
/// once per its own period, so a deadline shorter than two of its periods can pass first, and the late answer is
/// dropped.
typedef struct sen_deadline
{
  uint32_t size;
  uint32_t reserved0;
  int64_t timeout_ns;
} sen_deadline;

/// A completion: the outcome, the return value's bare encoding on OK and nothing otherwise, and a message on a
/// failure: Sen's, or this library's for DEADLINE and CALLER_STOPPED. Runs once per call, on the caller's runner:
/// during Sen's drain, just after it, or at the host's stop. A value staged or an event raised inside a completion at
/// the host's stop is never committed.
typedef void (*sen_call_done_fn)(void* user,
                                 SEN_BORROWED sen_call call,
                                 int32_t outcome,
                                 SEN_BORROWED const uint8_t* result,
                                 size_t result_len,
                                 SEN_BORROWED const char* message);

/// Calls a method with the arguments' bare encodings in declaration order. It goes through the class's generated
/// interface where its glue is linked, and by name otherwise. on_done runs once, never inside this call; with a NULL
/// on_done the call runs and no completion is delivered. The runner.
/// SEN_E_NO_SUCH_MEMBER; SEN_E_UNSUPPORTED for a local method; SEN_E_TYPE_MISMATCH for bytes that are not the
/// arguments; SEN_E_REFUSED with Sen's text for a value its type refuses, when the call goes through generated code
/// (by name such a value is sent as given); SEN_E_STATE for an owned object not yet published, or inside a completion
/// or hook this library runs at the host's stop, which for an object a pipeline built is after its unregistered hook.
sen_status sen_object_call(sen_object obj,
                           uint32_t method_id,
                           const uint8_t* args,
                           size_t args_len,
                           const sen_deadline* deadline,
                           sen_call_done_fn on_done,
                           void* user,
                           sen_free_fn user_free,
                           sen_call* out);

/// Asks the owner to set a writable property to the value's bare encoding. SEN_CALL_OK means the owner staged it, for
/// its next commit; SEN_CALL_REFUSED carries the owner's refusal and its text, or any other failure Sen reports with
/// a text only, such as "object not found" from another process. SEN_E_NO_SUCH_MEMBER; SEN_E_UNSUPPORTED for a
/// property that is not writable; SEN_E_TYPE_MISMATCH for bytes not of its type; SEN_E_STATE for an owned object not
/// yet published, or inside a completion or hook this library runs at the host's stop, as for sen_object_call. The
/// runner.
sen_status sen_object_request(sen_object obj,
                              uint32_t property_id,
                              const uint8_t* value,
                              size_t value_len,
                              const sen_deadline* deadline,
                              sen_call_done_fn on_done,
                              void* user,
                              sen_free_fn user_free,
                              sen_call* out);

/// Withholds the call's completion: the call runs to its answer and on_done is never called. user_free runs in the
/// host's next cycle, or at the host's stop. A no-op on a call already completed; SEN_E_STATE while that call's
/// completion runs, from inside it or from another thread. Any thread, while the caller still holds the call.
sen_status sen_call_withhold_completion(sen_call call);

/// Drops the caller's hold on the call, once. The completion still runs, or has run; user_free belongs to the
/// completion and never runs here. SEN_E_STATE for a second release while the completion has not run; once it has,
/// the first release freed the call. Any thread.
sen_status sen_call_release(sen_call call);

// ---------------------------------------------------------------------------------------------------------------
// Event and change registrations
// ---------------------------------------------------------------------------------------------------------------

/// A registration on one object. It lasts until it is released, or until its host's stop.
typedef struct sen_registration_s* sen_registration;

/// An event: the arguments' bare encodings in declaration order, and commit_time, the owner's last commit before the
/// raise. Runs on the registering host's runner, during its drain.
typedef void (*sen_event_fn)(void* user,
                             SEN_BORROWED sen_object obj,
                             SEN_BORROWED const uint8_t* args,
                             size_t args_len,
                             sen_timestamp_ns commit_time);

/// A change: the property's value as read at delivery, as one block (see sen_object_get), and Sen's creation time of
/// the change. Runs on the registering host's runner, during its drain.
typedef void (*sen_changed_fn)(void* user,
                               SEN_BORROWED sen_object obj,
                               SEN_BORROWED const uint8_t* block,
                               size_t block_len,
                               sen_timestamp_ns commit_time);

/// Registers by id for an event of the object, or for changes of one of its properties, through the class's generated
/// interface where its glue is linked and by name otherwise; a static property's changes always go by name. The
/// callback gets this object's handle, which the registration keeps alive. SEN_E_NO_SUCH_MEMBER; SEN_E_STATE once the
/// host's stop has begun, and for an object a pipeline built outside its registered life. The runner. Limits says when
/// a delivery can be dropped or race a registration.
sen_status sen_object_on_event(sen_object obj,
                               uint32_t event_id,
                               sen_event_fn on_event,
                               void* user,
                               sen_free_fn user_free,
                               sen_registration* out);
sen_status sen_object_on_changed(sen_object obj,
                                 uint32_t property_id,
                                 sen_changed_fn on_changed,
                                 void* user,
                                 sen_free_fn user_free,
                                 sen_registration* out);

/// Ends the registration and frees the handle: a queued delivery does nothing, and user_free runs here. The runner;
/// SEN_E_STATE from inside this registration's own delivery. The host's stop ends the registration and runs its
/// user_free; after that, this only frees the handle, from any thread. A failure frees nothing and leaves the handle
/// valid; after SEN_OK it must not be used again.
sen_status sen_registration_release(sen_registration reg);

// ---------------------------------------------------------------------------------------------------------------
// Member ids and type descriptions
// ---------------------------------------------------------------------------------------------------------------

/// What a name is hashed as. A property, a method and an event of the same name have different ids. A class is
/// hashed over its package-qualified name.
typedef enum sen_member_kind
{
  SEN_MEMBER_UNKNOWN = 0,
  SEN_MEMBER_PROPERTY = 1,
  SEN_MEMBER_METHOD = 2,
  SEN_MEMBER_EVENT = 3,
  SEN_MEMBER_CLASS = 4,
  SEN_MEMBER_FORCE_I32 = 0x7fffffff
} sen_member_kind;

/// The id Sen's hash gives a member of that kind and name, the same on every platform, so a caller with no generated
/// code can name a member. The id does not depend on the class: a property name in two classes has one id.
/// SEN_E_INVALID_ARGUMENT for an unknown kind or an empty name. Any thread.
sen_status sen_member_id(sen_member_kind kind, const char* name, uint32_t* out);

/// A type the kernel's registry holds, by package-qualified name, as Sen's CustomTypeSpec in its wire encoding: what
/// kernels exchange and recordings store. A class lists its own members and names its parents. SEN_E_NOT_FOUND for a
/// name the registry does not hold; SEN_E_STATE before the host runs (in preload, load and init), and for an object a
/// pipeline built before its registered hook. The runner.
sen_status sen_host_type_describe(sen_host host, const char* qualified_name, uint8_t* out, size_t cap, size_t* needed);

/// The same description for the object's class. For a class this process has no generated code for, it is the class
/// the kernel built from the publisher's description. The runner.
sen_status sen_object_class_describe(sen_object obj, uint8_t* out, size_t cap, size_t* needed);

// ---------------------------------------------------------------------------------------------------------------
// Sources
// ---------------------------------------------------------------------------------------------------------------

/// The source at a "session.bus" address, where objects are found and published. SEN_E_INVALID_ARGUMENT for a
/// malformed address; SEN_E_INTERNAL with Sen's message for anything else; SEN_E_STATE before the host runs (in
/// preload, load and init), and for an object a pipeline built outside its registered life. The runner.
sen_status sen_host_source_take(sen_host host, const char* address, sen_source* out);

/// Drops this library's hold on the source; the participant leaves the bus when its last holder lets go. The handle
/// stays valid, and an entry given it afterwards returns SEN_E_STATE. SEN_E_STATE while owned objects built through
/// this host are published on it. The runner.
sen_status sen_source_release(sen_source source);

// ---------------------------------------------------------------------------------------------------------------
// Owned objects: publishing
// ---------------------------------------------------------------------------------------------------------------

// An owned object is an object of a linked class that this library builds through the class's generated code, with
// its method bodies and hooks in the binding. Its handle is a sen_object, so the reads above work on it too. Every
// entry here returns SEN_E_NOT_OWNED for a handle that is not an owned object, and runs on the owner's runner only.

/// Where a method body writes its return value. Valid inside the body only; it takes one write.
typedef struct sen_sink_s* sen_sink;

/// The hook of a checked property: return nonzero to accept the value, given as its bare encoding. Sen calls it on the
/// owner's runner whenever that property is staged, by the owner or through a request. Inside it, staging, raising,
/// calling, requesting, registering, subscribing, building, publishing, removing and releasing an owned object return
/// SEN_E_STATE.
typedef sen_bool (*sen_accepts_fn)(void* user,
                                   SEN_BORROWED sen_object self,
                                   uint32_t property_id,
                                   SEN_BORROWED const uint8_t* value,
                                   size_t value_len);

/// A lifecycle hook of the object, on the owner's runner. It returns nothing: a component's object reports a failure
/// with sen_component_report_failure; an object a pipeline built, and an object built through its host, report one
/// with sen_owned_fail_hook.
typedef void (*sen_lifecycle_fn)(void* user, SEN_BORROWED sen_object self);

/// The last hook of an object a pipeline built, on the pipeline's thread, after this library has released what the
/// object held at its removal; every entry on the object then returns SEN_E_DETACHED. Return SEN_OK, or a failure
/// after sen_set_last_error, which Sen receives as the object's failure in its removal.
typedef sen_status (*sen_released_fn)(void* user, SEN_BORROWED sen_object self);

/// Sen's refusal of the object's add, on the owner's runner, after the add returned and before the owner's next cycle
/// hook. reason is SEN_REFUSAL_DUPLICATE_NAME: a name in the object's batch is already used on the bus by another
/// object of this process. A rejection by another process is not reported (see Limits). Publishing or removing inside
/// it returns SEN_E_STATE.
typedef void (*sen_publication_refused_fn)(void* user,
                                           SEN_BORROWED sen_object self,
                                           int32_t reason,
                                           SEN_BORROWED const char* detail);

/// Why a publication was refused. Treat a value you do not recognise as a refusal for a reason this header does not
/// name.
typedef enum sen_refusal_reason
{
  SEN_REFUSAL_UNKNOWN = 0,
  SEN_REFUSAL_DUPLICATE_NAME = 1,
  SEN_REFUSAL_FORCE_I32 = 0x7fffffff
} sen_refusal_reason;

/// A method's body. It gets the arguments' bare encodings in declaration order, and writes the return value's bare
/// encoding once through sen_sink_write, or nothing for void. Return SEN_OK, or a failure after sen_set_last_error:
/// the caller then sees the body's failure with that text. Runs on the owner's runner, during its drain.
typedef sen_status (*sen_method_fn)(void* user,
                                    SEN_BORROWED sen_object self,
                                    SEN_BORROWED const uint8_t* args,
                                    size_t args_len,
                                    SEN_BORROWED sen_sink result);

/// A deferred method's pending answer, an opaque number; never dereference it. It fails as OBJECT_GONE when
/// sen_source_remove or its pipeline removes the object, or at the owner's host's stop (see Limits for the callers
/// that then get no answer).
typedef struct sen_deferred_s* sen_deferred;

/// A deferred method's body: as sen_method_fn, with the answer in place of the sink. The binding answers inside the
/// body or later, on the owner's runner, through sen_deferred_complete or sen_deferred_fail. A failure returned here
/// answers the caller at once with the body's text; sen_deferred_complete or sen_deferred_fail on that answer then
/// returns SEN_E_STATE.
typedef sen_status (*sen_deferred_fn)(void* user,
                                      SEN_BORROWED sen_object self,
                                      SEN_BORROWED const uint8_t* args,
                                      size_t args_len,
                                      sen_deferred answer);

/// What the binding implements for one owned object; copied at the call. user is the binding's until the object
/// leaves its source, is released unpublished, or its host stops; user_free then runs on the runner. For an object a
/// pipeline built, Exported classes says when and on which thread it runs.
/// methods holds one body per method that is not local, parents' first, in the type description's order. A deferred
/// method's slot holds its sen_deferred_fn cast to sen_method_fn; a NULL body fails its calls. A local method has no
/// slot, because only the owner's own code, in the binding, calls it. pre_drain and pre_commit run only when set; a
/// NULL accepts accepts every value.
/// released is read only for an object a pipeline built.
/// Write size with sizeof.
typedef struct sen_impl_table
{
  uint32_t size;
  uint32_t reserved0;
  void* user;
  sen_free_fn user_free;
  sen_accepts_fn accepts;
  sen_publication_refused_fn on_publication_refused;
  sen_lifecycle_fn registered;
  sen_lifecycle_fn update;
  sen_lifecycle_fn unregistered;
  sen_lifecycle_fn pre_drain;
  sen_lifecycle_fn pre_commit;
  const sen_method_fn* methods;
  uint64_t method_count;
  sen_released_fn released;
} sen_impl_table;

/// Builds an object of a linked class through its generated code, from the static properties' bare encodings in
/// ctor, parents' first. Nobody sees it before sen_source_add. It belongs to the host and shares its runner and its
/// queue, and stops with it. SEN_E_NOT_FOUND for a class the kernel does not know; SEN_E_UNSUPPORTED for an abstract
/// class or one whose glue is not linked; SEN_E_INVALID_ARGUMENT for a wrong method_count; SEN_E_TYPE_MISMATCH for
/// ctor bytes that are not exactly those values; SEN_E_REFUSED with Sen's text; SEN_E_STATE before the host runs (in
/// preload, load and init), once the host's stop has begun, and for an object a pipeline built outside its registered
/// life. The runner.
sen_status sen_host_owned_take_new(sen_host host,
                                   uint32_t class_id,
                                   const char* name,
                                   const uint8_t* ctor,
                                   size_t ctor_len,
                                   const sen_impl_table* impl,
                                   sen_object* out);

/// Stages a property's next value from its bare encoding, through the class's setter, so the checked hook and a
/// quantity's range apply. On failure nothing is staged: SEN_E_NO_SUCH_MEMBER; SEN_E_UNSUPPORTED for a static property
/// the constructor sets; SEN_E_STATE for a read-only static one once its add has returned (for an object a pipeline
/// built, once its registered hook has returned), or inside an accepts hook; SEN_E_TYPE_MISMATCH for bytes not of its
/// type; SEN_E_REFUSED with Sen's text.
sen_status sen_owned_stage(sen_object owned, uint32_t property_id, const uint8_t* value, size_t value_len);

/// Raises an event of a published owned object through its class's generated emitter, from the arguments' bare
/// encodings in declaration order. It is sent at the owner's commit, or with emit_now as Sen's Emit::now, which is
/// also queued and never reaches another process. SEN_E_STATE while Sen does not hold the object registered, and
/// inside an accepts hook; SEN_E_DETACHED once removed; SEN_E_TYPE_MISMATCH; SEN_E_REFUSED for a refused value;
/// SEN_E_NO_SUCH_MEMBER.
sen_status sen_owned_raise(sen_object owned,
                           uint32_t event_id,
                           const uint8_t* args,
                           size_t args_len,
                           sen_bool emit_now);

/// The property's next value as its bare encoding: what was staged this cycle, or else the current value. A static
/// property reads its one value. SEN_E_NO_SUCH_MEMBER.
sen_status sen_owned_staged(sen_object owned, uint32_t property_id, uint8_t* out, size_t cap, size_t* needed);

/// The property's current value as its bare encoding: what the last commit published and consumers read, whatever
/// was staged since. A static property reads its one value. SEN_E_NO_SUCH_MEMBER.
sen_status sen_owned_current(sen_object owned, uint32_t property_id, uint8_t* out, size_t cap, size_t* needed);

/// Drops the binding's handle. An object not published is freed with it, its user_free first. A published one stays
/// published until its host's stop, and its hooks still call into the binding until then. One released inside its own
/// add or remove is freed when that call leaves it unpublished. Once the host's stop has reached its owned objects,
/// after its pending calls have completed, this is the only entry the handle takes: call it once, from any thread.
/// SEN_E_STATE inside an accepts hook, where nothing is released: release it after the hook returns.
/// SEN_E_UNSUPPORTED for an object a pipeline built, which its pipeline lets go.
sen_status sen_owned_release(sen_object owned);

/// Publishes owned objects. On success, registered() and a commit run inside this call for each object; consumers see
/// them at the next commit. The runner.
///
/// On failure nothing stays published: SEN_E_NOT_OWNED; SEN_E_DETACHED for one removed; SEN_E_REFUSED for an object or
/// name repeated in the batch or on this source, or for an object a pipeline built, which its pipeline publishes;
/// SEN_E_STATE for a released source, for one already published or busy in Sen (see sen_source_remove), or once the
/// host's stop has begun.
///
/// When Sen refuses the batch, this call returns SEN_OK and none of the batch stays published: each object Sen took
/// runs registered() and then unregistered() inside this call, one Sen refused runs no hook, and
/// on_publication_refused runs later for each object the binding still holds.
///
/// When a hook fails inside this call (see sen_owned_fail_hook), each object whose registered() ran runs
/// unregistered() inside it, no on_publication_refused follows, and this call returns SEN_E_INTERNAL with the
/// failure's text.
sen_status sen_source_add(sen_source source, const sen_object* owned, size_t count);

/// Removes published objects from the source. unregistered() runs inside this call for each, then user_free; every
/// entry on the handle but its release then returns SEN_E_DETACHED. The runner.
///
/// A refusal removes nothing: SEN_E_NOT_OWNED; SEN_E_DETACHED for one removed; SEN_E_REFUSED for an object listed
/// twice, or for an object a pipeline built; SEN_E_STATE for a released source, for one this source does not publish,
/// one busy in Sen (inside its own add, remove, update, pre_drain or pre_commit), or once the host's stop has begun.
///
/// When an unregistered() fails inside this call (see sen_owned_fail_hook), every object of the batch is removed all
/// the same, and this call returns SEN_E_INTERNAL with the failure's text.
sen_status sen_source_remove(sen_source source, const sen_object* owned, size_t count);

/// Writes a method body's return value as its bare encoding. SEN_E_STATE for a second write, a write after the body
/// returned, or one from another thread; SEN_E_TYPE_MISMATCH for any bytes from a void method. Bytes that are not
/// exactly one value of the return type fail the call.
sen_status sen_sink_write(sen_sink sink, const uint8_t* bytes, size_t len);

/// Gives a deferred method's answer: the return value's bare encoding, or nothing for void. SEN_E_STATE for an answer
/// already given or failed, or one that is not this object's; SEN_E_DETACHED once the object has left its source or
/// its host has stopped, which failed its pending answers; SEN_E_TYPE_MISMATCH for bytes that are not exactly the
/// value, which fails the call.
sen_status sen_deferred_complete(sen_object owned, sen_deferred answer, const uint8_t* bytes, size_t len);

/// Fails a deferred method's call: the caller sees the body's failure with this text, UTF-8 and NUL-terminated; a NULL
/// or empty message gives a fixed text. Statuses as for sen_deferred_complete, except SEN_E_TYPE_MISMATCH.
sen_status sen_deferred_fail(sen_object owned, sen_deferred answer, const char* message);

// ---------------------------------------------------------------------------------------------------------------
// Exported classes, built by a pipeline
// ---------------------------------------------------------------------------------------------------------------

// A class of the binding that implements a linked class can be exported. A pipeline's objects entry that names it then
// builds an object of it, as for a class exported from C++. The pipeline owns the object: its hooks run on the
// pipeline's thread. The pipeline drops the object at its unload. Its user_free runs when the object is destroyed, on
// the thread that drops the last reference to it, which can be another component's runner; if the object still
// exists when the kernel's run ends, it runs then, on the library's thread. Every entry on its handle that needs the
// runner returns SEN_E_DETACHED from the object's removal on (see sen_released_fn), before user_free runs; for an
// object its pipeline never published, from user_free on.

/// Builds the binding's object for a pipeline's objects entry, on the library's thread at the pipeline's start. It
/// gets the entry's name and the class's static properties' bare encodings in the constructor's order, parents'
/// first. It builds the object through sen_owned_take_exported and returns SEN_OK, or a failure after
/// sen_set_last_error, which fails the pipeline's start with that text.
typedef sen_status (*sen_export_make_fn)(void* user,
                                         SEN_BORROWED const char* name,
                                         SEN_BORROWED const uint8_t* ctor,
                                         size_t ctor_len);

/// Exports class_name as an implementation of class_id in package: make builds the object of every objects entry
/// that names "package.class_name". Process-wide, before sen_kernel_take_new; exporting the same name and class again
/// replaces make and user. SEN_E_NOT_FOUND when no package declares class_id; SEN_E_UNSUPPORTED when the class cannot
/// be built; SEN_E_INVALID_ARGUMENT when class_id is another package's, or the name is empty or dotted;
/// SEN_E_REFUSED when the name is another class's or a linked type's; SEN_E_STATE while a kernel holds the types, from
/// its preload until its run returns.
sen_status sen_export_class(uint32_t class_id,
                            const char* package,
                            const char* class_name,
                            sen_export_make_fn make,
                            void* user);

/// Builds, inside a make, the object it is asked for, as sen_host_owned_take_new does for a host. The object is used
/// on the make's thread until make returns, then on the pipeline's thread from its registered hook on. SEN_E_STATE
/// outside a make, or for a second object; SEN_E_INVALID_ARGUMENT for another class or name, or a wrong method_count;
/// SEN_E_TYPE_MISMATCH for ctor bytes that are not exactly the values; SEN_E_REFUSED with Sen's text.
sen_status sen_owned_take_exported(uint32_t class_id,
                                   const char* name,
                                   const uint8_t* ctor,
                                   size_t ctor_len,
                                   const sen_impl_table* impl,
                                   sen_object* out);

/// Reports a lifecycle hook's failure from inside the hook of an object a pipeline built, or of an object built
/// through its host. Sen receives it as an exception once the hook returns, as from a C++ object, and ends the
/// process; when a registered or unregistered hook fails inside sen_source_add or sen_source_remove, that entry
/// returns SEN_E_INTERNAL with the failure's text instead. SEN_E_STATE outside a hook of the object;
/// SEN_E_UNSUPPORTED for a component's object, which reports with sen_component_report_failure.
sen_status sen_owned_fail_hook(sen_object owned, const char* what);

// ---------------------------------------------------------------------------------------------------------------
// Subscriptions and the store
// ---------------------------------------------------------------------------------------------------------------

// A column's address holds until the store grows, which raises the view's generation. The bytes are valid for the
// cycle that reads them; this library changes them only in its cycle step (see Conventions). An object is
// identified by its set, stable index and generation; a slot is reused only with its generation raised.

/// How a column's cells hold their values.
typedef enum sen_cell_layout
{
  SEN_CELL_UNKNOWN = 0,
  /// The value's bare encoding in place, zero-padded to the column's stride: every bounded type whose widest value fits
  /// a uint32_t stride.
  SEN_CELL_INLINE = 1,
  /// Eight bytes, a uint32_t offset then a uint32_t length, into the set's variable-length area, where the value's
  /// bare encoding lies: a string, an unbounded sequence, anything holding one, or a bounded type too wide for a
  /// uint32_t stride.
  SEN_CELL_OFFSET = 2,
  SEN_CELL_FORCE_I32 = 0x7fffffff
} sen_cell_layout;

/// A stable index whose slot is free carries this as its position.
#define SEN_STORE_NO_POSITION 0xffffffffu

/// One selected property of one class set. The cell of dense position p is at cells + p * stride.
typedef struct sen_store_column
{
  uint32_t size;
  uint32_t property_id;
  uint32_t layout;
  uint32_t stride;
  const uint8_t* cells;
} sen_store_column;

/// One class set: the objects of one class, packed at dense positions 0 to count - 1. A stable index below
/// capacity names a slot. ids, commit_times and indices are indexed by dense position, indices giving each object's
/// stable index; positions and generations are indexed by stable index, positions giving the dense position and
/// generations the incarnation. commit_times holds each object's last commit; objects of one producer can differ
/// within one cycle.
typedef struct sen_store_set
{
  uint32_t size;
  uint32_t class_id;
  uint32_t column_count;
  uint32_t column_size;
  const sen_store_column* columns;
  uint32_t count;
  uint32_t capacity;
  const sen_object_id* ids;
  const int64_t* commit_times;
  const uint32_t* indices;
  const uint32_t* positions;
  const uint32_t* generations;
  const uint8_t* area;
  uint64_t area_bytes;
} sen_store_set;

/// An arrival or a departure of this cycle: where the object sits, or sat, and the generation it carried.
typedef struct sen_store_slot
{
  uint32_t size;
  uint32_t set;
  uint32_t index;
  uint32_t generation;
  sen_object_id id;
  uint32_t reserved0;
} sen_store_slot;

/// One object whose values this update changed, at its dense position after this update's departures, and which of
/// its columns changed. An object absent from the list kept its values, though its cells can move: a departure moves
/// the set's last object into the freed position, and compacting the area changes offset cells. masks_at indexes the
/// view's mask words; a set needs (column_count + 63) / 64 of them, bit i standing for column i.
typedef struct sen_store_change
{
  uint32_t size;
  uint32_t set;
  uint32_t position;
  uint32_t masks_at;
} sen_store_change;

/// The control block a binding maps once. Its address holds for the subscription's life. When generation changes,
/// re-read every address reached through it; the counts, the lists and the cells can change at any update without it.
/// cycle counts this library's updates of the store; mapped_bytes is the size of every buffer the store holds. changed
/// lists the objects whose values this update changed, stepped by change_size, and masks holds their mask words: a
/// binding patches from it instead of reading every cell.
typedef struct sen_store_view
{
  uint32_t size;
  uint32_t reserved0;
  uint64_t generation;
  uint64_t cycle;
  uint32_t set_count;
  uint32_t set_size;
  const sen_store_set* sets;
  uint32_t added_count;
  uint32_t removed_count;
  uint32_t slot_size;
  uint32_t reserved1;
  const sen_store_slot* added;
  const sen_store_slot* removed;
  uint64_t mapped_bytes;
  uint32_t changed_count;
  uint32_t change_size;
  const sen_store_change* changed;
  const uint64_t* masks;
} sen_store_view;

/// Subscribes with Sen's query on the source, or, with a NULL source, on the one its FROM names. With a class named,
/// the query must select it, and every object arrives in one set laid out from that class. With NULL, each class met
/// gets its own set (see Limits for a WHERE member a class lacks). property_ids selects the columns; none means all,
/// an id given twice gives one column, and an id a class lacks gives that class's set no column, with no error.
/// SEN_E_NOT_FOUND for an unknown class, or a WHERE member the named class lacks; SEN_E_INVALID_ARGUMENT for a query
/// that names no bus or does not select the named class, or for a source of another host; SEN_E_INTERNAL with Sen's
/// message for a query it cannot compile; SEN_E_STATE before the host runs (in preload, load and init), for a released
/// source, once the host's stop has begun, and for an object a pipeline built outside its registered life. The runner.
sen_status sen_host_subscription_take_new(sen_host host,
                                          sen_source source,
                                          const char* query,
                                          const char* class_qualified_name,
                                          const uint32_t* property_ids,
                                          size_t n,
                                          sen_subscription* out);

/// The number of objects present, over every set. The runner.
sen_status sen_subscription_count(sen_subscription sub, size_t* out);

/// The store's control block, described at sen_store_view; one call is enough. The runner.
sen_status sen_subscription_store(sen_subscription sub, const sen_store_view** out);

/// A present object by its id, or by its name. The lookup by name walks every present object. The handle is valid
/// until the object leaves the set, until sen_subscription_release, or until the host's stop; sen_object_take_ref
/// keeps it past all three, until sen_object_release drops the last reference taken (see sen_object).
/// SEN_E_NOT_FOUND when no present object has it. The runner.
sen_status sen_subscription_object_borrow(sen_subscription sub, sen_object_id id, sen_object* out);
sen_status sen_subscription_object_borrow_by_name(sen_subscription sub, const char* name, sen_object* out);

/// The object at a stable index of a set, while the slot carries that generation. SEN_E_NOT_FOUND once the object
/// has left or the slot was reused. The runner.
sen_status sen_subscription_object_at(sen_subscription sub,
                                      uint32_t set,
                                      uint32_t index,
                                      uint32_t generation,
                                      sen_object* out);

/// Releases the subscription and frees its store. No departures are reported; a consumer that wants them reads the
/// store a last time before releasing. The runner.
sen_status sen_subscription_release(sen_subscription sub);

// ---------------------------------------------------------------------------------------------------------------
// Dead reckoning: Sen's functions over situations, with no handle and no state
// ---------------------------------------------------------------------------------------------------------------

// Every entry here calls Sen's public dead reckoning functions on situation blocks and keeps nothing between calls,
// so any thread may use them. A situation is passed as one block of SEN_DR_SITUATION_BYTES in Sen's wire encoding,
// unaligned: uint8_t is_frozen; int64_t time_ns; f64 x, y, z; f32 psi, theta, phi; f32 velocity x, y, z; f32 angular
// velocity x, y, z; f32 acceleration x, y, z; f32 angular acceleration x, y, z.
//
// A writer is Sen's SettableDeadReckoner, which stages a new spatial when its extrapolation drifts too far; a reader is
// Sen's DeadReckoner. Every entry returns SEN_E_INVALID_ARGUMENT, with nothing written, for a length other than whole
// blocks (one, or count where count is passed). An entry that takes cap writes nothing when it returns
// SEN_E_BUFFER_TOO_SMALL.

/// The size of a situation block. A geodetic situation is the same block, with latitude and longitude in degrees and
/// altitude in metres as the three f64, the orientation, velocity and acceleration against North-East-Down, and the
/// angular velocity and acceleration in body axes.
#define SEN_DR_SITUATION_BYTES 93u

/// The algorithm that goes with every situation, Sen's SpatialAlgorithm by value; 5 to 8 are body-referenced. A
/// situation does not record its frame, so the algorithm is passed with it, as an int32_t.
typedef enum sen_dr_algorithm
{
  SEN_DR_STATIC = 0,
  SEN_DR_FPW = 1,
  SEN_DR_RPW = 2,
  SEN_DR_RVW = 3,
  SEN_DR_FVW = 4,
  SEN_DR_FPB = 5,
  SEN_DR_RPB = 6,
  SEN_DR_RVB = 7,
  SEN_DR_FVB = 8,
  SEN_DR_ALGORITHM_FORCE_I32 = 0x7fffffff
} sen_dr_algorithm;

/// The frame a writer tags its staged alternative with. Numbered from 1, so a zero reference_system, as in a
/// zero-filled sen_dr_threshold, returns SEN_E_INVALID_ARGUMENT from sen_dr_classify and sen_dr_from_geodetic.
typedef enum sen_dr_reference_system
{
  SEN_DR_UNKNOWN = 0,
  SEN_DR_WORLD = 1,
  SEN_DR_BODY = 2,
  SEN_DR_REFERENCE_SYSTEM_FORCE_I32 = 0x7fffffff
} sen_dr_reference_system;

/// How far an extrapolation may drift from the data before a writer stages: a distance per axis in metres, an
/// angle between orientations in radians, and the frame the staged alternative is tagged with. Write size with
/// sizeof.
typedef struct sen_dr_threshold
{
  uint32_t size;
  uint32_t reserved0;
  double distance_m;
  float orientation_rad;
  int32_t reference_system;
} sen_dr_threshold;

/// Sen's smoothing configuration, the fields the smoothing function reads: durations in nanoseconds, damping as plain
/// numbers. Sen's fields smoothing, useCommitTimeAsOrigin and algorithm have no counterpart here: a caller smooths by
/// calling sen_dr_smooth, writes in each situation's time_ns the instant sen_dr_extrapolate moves it from, and passes
/// each situation's algorithm. Write size with sizeof.
typedef struct sen_dr_config
{
  uint32_t size;
  uint32_t reserved0;
  double max_distance_m;
  int64_t max_delta_ns;
  int64_t smoothing_interval_ns;
  int64_t position_convergence_ns;
  double position_damping;
  int64_t orientation_convergence_ns;
  double orientation_damping;
} sen_dr_config;

/// Writes Sen's defaults into either struct, so no binding restates them; NULL skips one. SEN_E_INVALID_ARGUMENT for
/// a size other than this header's, and nothing is written. Any thread.
sen_status sen_dr_defaults(sen_dr_config* config, sen_dr_threshold* threshold);

/// Moves each of count situations from its own instant to at by its algorithm, on the clock the situations are
/// stamped on, and writes count situations to out. SEN_E_INVALID_ARGUMENT, with nothing written, for a count of zero
/// or an algorithm outside 0 to 8. Any thread.
sen_status sen_dr_extrapolate(const int32_t* algorithms,
                              const uint8_t* situations,
                              size_t situations_len,
                              size_t count,
                              sen_timestamp_ns at,
                              uint8_t* out,
                              size_t cap,
                              size_t* needed);

/// Sen's smoothing over the caller's state. smoothed holds count blocks that the caller keeps between cycles, rewritten
/// in place; updates holds count fresh extrapolations. SEN_E_INVALID_ARGUMENT, with nothing written, for a count of
/// zero, an algorithm outside 0 to 8, or a config whose size is not this header's. For a body-referenced algorithm
/// the update is copied over the state, as Sen's reader does. A NULL config means Sen's defaults. answers, unless NULL,
/// receives one byte per situation: 1 where Sen smoothed, 0 where it replaced the state or the algorithm is
/// body-referenced. Any thread.
sen_status sen_dr_smooth(const int32_t* algorithms,
                         uint8_t* smoothed,
                         size_t smoothed_len,
                         size_t count,
                         const uint8_t* updates,
                         size_t updates_len,
                         const sen_dr_config* config,
                         sen_bool* answers);

/// Sen's staging test: out is 1 when the position differs by distance_m or more on any axis, or the orientations'
/// quaternion dot product is below orientation_cos, which the caller computes once as cos(orientation_rad / 2);
/// 0 otherwise. SEN_E_INVALID_ARGUMENT for a negative distance or a cosine outside [-1, 1]. Any thread.
sen_status sen_dr_exceeds(const uint8_t* truth,
                          size_t truth_len,
                          const uint8_t* extrapolated,
                          size_t extrapolated_len,
                          double distance_m,
                          double orientation_cos,
                          sen_bool* out);

/// The alternative Sen's writer would stage for this situation under this frame, with Sen's own thresholds for
/// moving, accelerating and rotating. SEN_E_INVALID_ARGUMENT for a frame other than world or body. Any thread.
sen_status sen_dr_classify(const uint8_t* situation,
                           size_t situation_len,
                           int32_t reference_system,
                           int32_t* algorithm);

/// Sen's conversion from Earth-centred to geodetic: latitude, longitude and altitude, the orientation, and the velocity
/// and acceleration against North-East-Down. The vectors are rotated from Earth-centred axes for a world-referenced
/// algorithm and from the body axes for a body-referenced one, as Sen's reader does. SEN_E_INVALID_ARGUMENT for an
/// algorithm outside 0 to 8, and nothing is written. Any thread.
sen_status sen_dr_to_geodetic(int32_t algorithm,
                              const uint8_t* situation,
                              size_t situation_len,
                              uint8_t* out,
                              size_t cap,
                              size_t* needed);

/// The reverse conversion, also Sen's: the velocity and acceleration are rotated from North-East-Down into
/// Earth-centred axes for SEN_DR_WORLD, and into the body axes for SEN_DR_BODY, the frame a writer stages in.
/// SEN_E_INVALID_ARGUMENT, before Sen is asked and with nothing written, for a frame other than world or body, a
/// latitude outside [-90, 90] or a longitude outside [-180, 180]. Any thread.
sen_status sen_dr_from_geodetic(const uint8_t* geodetic,
                                size_t geodetic_len,
                                int32_t reference_system,
                                uint8_t* out,
                                size_t cap,
                                size_t* needed);

// ---------------------------------------------------------------------------------------------------------------
// Recordings: the folders Sen's recorder writes, read through Sen's db library with no kernel
// ---------------------------------------------------------------------------------------------------------------

// A recording is opened from its folder and read with cursors. The types come from the recording itself, so nothing
// generated is needed. Every entry here may be called from any thread: this library runs the calls on one recording
// and its cursors one at a time, but a release must not overlap another call given the same handle. A cursor keeps
// its recording's files and types until the cursor is released, even after sen_recording_release.
//
// A value read by name is Sen's Var, written as a kind byte from sen_value_kind and what that kind carries,
// little-endian and unaligned. A struct is a map of its fields, parents' included. A variant is a map with "type", the
// qualified name of its alternative's type or the name of a basic type such as f64, and "value". An enum
// is its enumerator's name, or its storage integer when no enumerator has that value; a quantity is its number, and
// an optional with no value is empty.
//
// A recording numbers the types and the events its entries name, from 0, in the order it meets them. A type's or an
// event's number holds until the recording's last handle is released, and only for that recording.

typedef struct sen_recording_s* sen_recording;
typedef struct sen_recording_cursor_s* sen_recording_cursor;

/// The kinds of a value read by name.
///   EMPTY      nothing follows
///   BOOL, U8   one byte
///   I16 to U64 the integer at its width
///   F32, F64   IEEE 754 at its width
///   DURATION   int64_t nanoseconds
///   TIMESTAMP  int64_t nanoseconds since the epoch
///   STRING     a uint32_t byte count, then the UTF-8 bytes
///   LIST       a uint32_t count, then that many values
///   MAP        a uint32_t count, then that many pairs of a key, written as a string's count and bytes, and a value,
///              in the order of the keys' bytes
typedef enum sen_value_kind
{
  SEN_VALUE_EMPTY = 0,
  SEN_VALUE_BOOL = 1,
  SEN_VALUE_U8 = 2,
  SEN_VALUE_I16 = 3,
  SEN_VALUE_U16 = 4,
  SEN_VALUE_I32 = 5,
  SEN_VALUE_U32 = 6,
  SEN_VALUE_I64 = 7,
  SEN_VALUE_U64 = 8,
  SEN_VALUE_F32 = 9,
  SEN_VALUE_F64 = 10,
  SEN_VALUE_DURATION = 11,
  SEN_VALUE_TIMESTAMP = 12,
  SEN_VALUE_STRING = 13,
  SEN_VALUE_LIST = 14,
  SEN_VALUE_MAP = 15,
  SEN_VALUE_FORCE_I32 = 0x7fffffff
} sen_value_kind;

/// What the recording's summary file says. Write size with sizeof.
typedef struct sen_recording_summary
{
  uint32_t size;
  uint32_t reserved0;
  sen_timestamp_ns first_time;
  sen_timestamp_ns last_time;
  uint32_t keyframe_count;
  uint32_t object_count;
  uint32_t type_count;
  uint32_t annotation_count;
  uint32_t indexed_object_count;
  uint32_t reserved1;
} sen_recording_summary;

/// What a cursor's entry is. A data cursor gives every kind but ANNOTATION; an annotation cursor gives ANNOTATION and
/// END. NONE is a cursor's entry before its first advance.
typedef enum sen_recording_entry_kind
{
  SEN_RECORDING_ENTRY_NONE = 0,
  SEN_RECORDING_ENTRY_PROPERTY_CHANGE = 1,
  SEN_RECORDING_ENTRY_EVENT = 2,
  SEN_RECORDING_ENTRY_KEYFRAME = 3,
  SEN_RECORDING_ENTRY_CREATION = 4,
  SEN_RECORDING_ENTRY_DELETION = 5,
  SEN_RECORDING_ENTRY_ANNOTATION = 6,
  SEN_RECORDING_ENTRY_END = 7,
  SEN_RECORDING_ENTRY_KIND_FORCE_I32 = 0x7fffffff
} sen_recording_entry_kind;

/// A cursor's entry: its kind and time; the object of a property change, an event, a creation or a deletion, else 0;
/// the property's or the event's id, else 0; and the size of what sen_recording_cursor_detail writes. Write size with
/// sizeof.
typedef struct sen_recording_entry
{
  uint32_t size;
  int32_t kind;
  sen_timestamp_ns time;
  sen_object_id object_id;
  uint32_t member_id;
  uint64_t detail_size;
} sen_recording_entry;

/// Opens the recording in that folder. SEN_E_NOT_FOUND when the folder does not exist; SEN_E_REFUSED, with the db
/// library's message, when it is not a recording that library reads. Any thread.
sen_status sen_recording_open(const char* path, sen_recording* out);

/// Releases the handle. The recording's files and types stay until its last cursor is released. A failure frees
/// nothing; after SEN_OK the handle must not be used again. Any thread.
sen_status sen_recording_release(sen_recording rec);

/// Reads the summary. Any thread.
sen_status sen_recording_summary_get(sen_recording rec, sen_recording_summary* out);

/// The qualified names of every type the recording holds, as a value read by name: a list of strings, in the order
/// of their bytes. Any thread.
sen_status sen_recording_type_names(sen_recording rec, uint8_t* out, size_t cap, size_t* needed);

/// A type the recording holds, by qualified name, as Sen's CustomTypeSpec read by name: the map Sen's Python module
/// for recordings gives for the type, where sen.TimeStamp is an alias of TimeStamp. SEN_E_NOT_FOUND for a name the
/// recording does not hold. Any thread.
sen_status sen_recording_type_describe(sen_recording rec,
                                       const char* qualified_name,
                                       uint8_t* out,
                                       size_t cap,
                                       size_t* needed);

/// The objects the recording indexed, as a value read by name: a list of maps with "objectId" and "indexId" (u32),
/// and "name", "session", "bus" and "type", the class's qualified name (strings). The first call reads the index
/// file; when it cannot be read, every call returns SEN_E_REFUSED with the db library's message. Any thread.
sen_status sen_recording_objects(sen_recording rec, uint8_t* out, size_t cap, size_t* needed);

/// The keyframes the recording indexed, in time order, as a value read by name: a list of maps with "offset" (u64)
/// and "time" (a timestamp). Statuses as for sen_recording_objects. Any thread.
sen_status sen_recording_keyframes(sen_recording rec, uint8_t* out, size_t cap, size_t* needed);

/// The indexed keyframe nearest that time, before or after it, the later one on a tie; found is false and nothing
/// else is written when the recording indexed none. Statuses as for sen_recording_objects. Any thread.
sen_status sen_recording_keyframe_nearest(sen_recording rec,
                                          sen_timestamp_ns time,
                                          sen_bool* found,
                                          uint64_t* offset,
                                          sen_timestamp_ns* at);

/// A cursor over every runtime entry, from the start. Any thread.
sen_status sen_recording_cursor_begin(sen_recording rec, sen_recording_cursor* out);

/// A cursor from the indexed keyframe at that offset. SEN_E_NOT_FOUND for an offset no indexed keyframe has; other
/// statuses as for sen_recording_objects. Any thread.
sen_status sen_recording_cursor_keyframe(sen_recording rec, uint64_t offset, sen_recording_cursor* out);

/// A cursor over the entries of one indexed object, by its index id. SEN_E_NOT_FOUND for an index id no indexed
/// object has; other statuses as for sen_recording_objects. Any thread.
sen_status sen_recording_cursor_object(sen_recording rec, uint32_t index_id, sen_recording_cursor* out);

/// A cursor over the annotations. Any thread.
sen_status sen_recording_cursor_annotations(sen_recording rec, sen_recording_cursor* out);

/// Moves the cursor to its next entry and reads it. A cursor at its end stays there. SEN_E_INVALID_ARGUMENT for a size
/// other than this header's, with the cursor where it was; SEN_E_INTERNAL, with the db library's message, for a file
/// that does not read, after which the cursor is at its end. Any thread.
sen_status sen_recording_cursor_advance(sen_recording_cursor cursor, sen_recording_entry* out);

/// What the cursor's entry holds beyond sen_recording_entry, in the order given, little-endian and unaligned. A
/// string is a uint32_t byte count then UTF-8; bytes are a uint32_t count then the bytes, in Sen's bare encoding.
///   PROPERTY_CHANGE  uint32_t type number, the property's name, the value's bytes
///   EVENT            uint32_t event number, the event's name, the arguments' bytes, one after another
///   KEYFRAME         a uint32_t count, then that many snapshots
///   CREATION         one snapshot
///   ANNOTATION       uint32_t type number, the value's bytes
///   others           nothing
/// A snapshot is: sen_object_id, the object's name, its session's, its bus's, the uint32_t type number of its class,
/// a uint32_t count of the class's properties, then that many bytes in the order sen_recording_type_info lists them,
/// empty for a property the snapshot lacks. Any thread.
sen_status sen_recording_cursor_detail(sen_recording_cursor cursor, uint8_t* out, size_t cap, size_t* needed);

/// Releases the cursor. A failure frees nothing; after SEN_OK the handle must not be used again. Any thread.
sen_status sen_recording_cursor_release(sen_recording_cursor cursor);

/// A numbered type, as a value read by name: a map with "name", the qualified name of a package's type or the name of
/// a basic type such as f64, and "properties", a list for a class, every property including its parents',
/// parents' first, and empty for any other type. Each property is a map with "name", "id" (u32) and "type", the
/// number of its type (u32). SEN_E_NOT_FOUND for a number the recording has not given. Any thread.
sen_status sen_recording_type_info(sen_recording rec, uint32_t type, uint8_t* out, size_t cap, size_t* needed);

/// Bytes in Sen's bare encoding read by name as the numbered type. SEN_E_NOT_FOUND for a number the recording has
/// not given; SEN_E_TYPE_MISMATCH when the bytes do not read as that type, or are left over after it. Any thread.
sen_status sen_recording_value(sen_recording rec,
                               uint32_t type,
                               const uint8_t* bytes,
                               size_t length,
                               uint8_t* out,
                               size_t cap,
                               size_t* needed);

/// An event's arguments' bytes read by name, as a list of one value per argument in declaration order. Statuses as
/// for sen_recording_value, with an event's number. Any thread.
sen_status sen_recording_event_args(sen_recording rec,
                                    uint32_t event,
                                    const uint8_t* bytes,
                                    size_t length,
                                    uint8_t* out,
                                    size_t cap,
                                    size_t* needed);

#ifdef __cplusplus
}  // extern "C"
#endif

#endif  // SEN_C_SEN_H
