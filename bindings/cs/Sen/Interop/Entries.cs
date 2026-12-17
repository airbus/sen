// === Entries.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;

namespace Sen.Interop
{
    // One delegate per exported entry of sen.h, in the header's order, each bound once at load. A const char*
    // is passed as NUL-terminated UTF-8 bytes the runtime encodes, never as a string; size_t is UIntPtr; a struct by
    // pointer is ref where the runtime always passes one and IntPtr where it may pass NULL; a callback or a handle is
    // IntPtr.

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate uint AbiVersionFn();

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status AbiDeclareFn(uint builtAgainst);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate IntPtr LastErrorFn();

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void SetLastErrorFn(byte[] message);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status AbiLayoutFn(int kind, uint[] values, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ConfigTakeFromYamlFileFn(byte[] path, out IntPtr config);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ConfigTakeFromYamlStringFn(byte[] yaml, out IntPtr config);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ConfigAddComponentFn(IntPtr config, ref ComponentDesc desc, ref ComponentHooks hooks, out IntPtr component);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ConfigReleaseFn(IntPtr config);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status KernelTakeNewFn(IntPtr config, out IntPtr kernel);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status KernelStartFn(IntPtr kernel);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status KernelRequestStopFn(IntPtr kernel, int exitCode);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status KernelJoinFn(IntPtr kernel, out int exitCode);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status KernelReleaseFn(IntPtr kernel);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ComponentReportFailureFn(IntPtr component, byte[] what);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ComponentReleaseFn(IntPtr component);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ComponentHostFn(IntPtr component, out IntPtr host);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status OwnedHostFn(IntPtr owned, out IntPtr host);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostReleaseFn(IntPtr host);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostRequestStopFn(IntPtr host, int exitCode);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status CountsReadFn(ref Counts counts);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostTimeFn(IntPtr host, out long timeNs);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostStartTimeFn(IntPtr host, out long timeNs);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostTargetCycleFn(IntPtr host, out long cycleNs, out byte present);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostStopRequestedFn(IntPtr host, out byte requested);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostIsVirtualTimeFn(IntPtr host, out byte virtualTime);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostSessionsFn(IntPtr host, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status LogFn(int level, byte[] logger, byte[] message);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status LogEnabledFn(int level, byte[] logger, out byte enabled);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostConfiguredBusesFn(IntPtr host, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostAppNameFn(IntPtr host, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostConfigFilePathFn(IntPtr host, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostImportedPackagesFn(IntPtr host, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostLoadedComponentsFn(IntPtr host, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostTransportVersionFn(IntPtr host, out uint version, out byte present);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ObjectIdOfFn(IntPtr obj, out uint id);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ObjectNameFn(IntPtr obj, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ObjectLastCommitFn(IntPtr obj, out long commitNs);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ObjectCallFn(IntPtr obj, uint methodId, byte[] args, UIntPtr argsLen, IntPtr deadline,
                                          IntPtr onDone, IntPtr user, IntPtr userFree, out IntPtr call);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ObjectRequestFn(IntPtr obj, uint propertyId, byte[] value, UIntPtr valueLen, IntPtr deadline,
                                             IntPtr onDone, IntPtr user, IntPtr userFree, out IntPtr call);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status CallWithholdCompletionFn(IntPtr call);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status CallReleaseFn(IntPtr call);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ObjectOnEventFn(IntPtr obj, uint eventId, IntPtr onEvent, IntPtr user, IntPtr userFree, out IntPtr registration);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ObjectOnChangedFn(IntPtr obj, uint propertyId, IntPtr onChanged, IntPtr user, IntPtr userFree, out IntPtr registration);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RegistrationReleaseFn(IntPtr registration);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status MemberIdFn(int kind, byte[] name, out uint id);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status HostSourceTakeFn(IntPtr host, byte[] address, out IntPtr source);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SourceReleaseFn(IntPtr source);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status OwnedTakeNewFn(IntPtr host, uint classId, byte[] name, byte[] ctor, UIntPtr ctorLen,
                                            ref ImplTable impl, out IntPtr owned);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status OwnedStageFn(IntPtr owned, uint propertyId, byte[] value, UIntPtr valueLen);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status OwnedRaiseFn(IntPtr owned, uint eventId, byte[] args, UIntPtr argsLen, byte emitNow);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status OwnedReadFn(IntPtr owned, uint propertyId, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status OwnedReleaseFn(IntPtr owned);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ExportMakeFn(IntPtr user, IntPtr name, IntPtr ctor, UIntPtr ctorLen);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status ExportClassFn(uint classId, byte[] package, byte[] className, IntPtr make, IntPtr user);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status OwnedTakeExportedFn(uint classId, byte[] name, byte[] ctor, UIntPtr ctorLen,
                                                 ref ImplTable impl, out IntPtr owned);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status OwnedFailHookFn(IntPtr owned, byte[] what);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SourceAddFn(IntPtr source, IntPtr[] owned, UIntPtr count);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SourceRemoveFn(IntPtr source, IntPtr[] owned, UIntPtr count);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SinkWriteFn(IntPtr sink, byte[] bytes, UIntPtr len);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DeferredCompleteFn(IntPtr owned, IntPtr answer, byte[] bytes, UIntPtr len);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DeferredFailFn(IntPtr owned, IntPtr answer, byte[]? message);

    // A model's glue library exports this as sen_<package>_link; it is not in sen.h, which names no model.
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status GlueLinkFn(ulong expectedToken);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SubscriptionTakeNewFn(IntPtr host, IntPtr source, byte[] query, byte[] classQualifiedName,
                                                   uint[] propertyIds, UIntPtr count, out IntPtr subscription);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SubscriptionStoreFn(IntPtr subscription, out IntPtr view);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SubscriptionObjectBorrowByNameFn(IntPtr subscription, byte[] name, out IntPtr obj);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SubscriptionObjectAtFn(IntPtr subscription, uint set, uint index, uint generation, out IntPtr obj);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status SubscriptionReleaseFn(IntPtr subscription);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DrDefaultsFn(ref DrConfig config, ref DrThreshold threshold);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DrExtrapolateFn(int[] algorithms, byte[] situations, UIntPtr situationsLen, UIntPtr count, long atNs,
                                             byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DrSmoothFn(int[] algorithms, byte[] smoothed, UIntPtr smoothedLen, UIntPtr count, byte[] updates,
                                        UIntPtr updatesLen, ref DrConfig config, byte[] answers);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DrExceedsFn(byte[] truth, UIntPtr truthLen, byte[] extrapolated, UIntPtr extrapolatedLen,
                                         double distanceM, double orientationCos, out byte exceeds);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DrClassifyFn(byte[] situation, UIntPtr situationLen, int referenceSystem, out int algorithm);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DrToGeodeticFn(int algorithm, byte[] situation, UIntPtr situationLen, byte[] buffer, UIntPtr cap,
                                            out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status DrFromGeodeticFn(byte[] geodetic, UIntPtr geodeticLen, int referenceSystem, byte[] buffer, UIntPtr cap,
                                              out UIntPtr needed);

    // Recordings. A slice of a byte array is passed as a ref to its first byte, which the marshaller pins for the call.

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingOpenFn(byte[] path, out IntPtr recording);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingReleaseFn(IntPtr recording);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingSummaryGetFn(IntPtr recording, ref RecordingSummaryInfo summary);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingReadFn(IntPtr recording, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingTypeDescribeFn(IntPtr recording, byte[] qualifiedName, byte[] buffer, UIntPtr cap,
                                                     out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingKeyframeNearestFn(IntPtr recording, long timeNs, out byte found, out ulong offset,
                                                        out long atNs);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingCursorMakeFn(IntPtr recording, out IntPtr cursor);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingCursorKeyframeFn(IntPtr recording, ulong offset, out IntPtr cursor);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingCursorObjectFn(IntPtr recording, uint indexId, out IntPtr cursor);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingCursorAdvanceFn(IntPtr cursor, ref RecordingEntryInfo entry);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingCursorDetailFn(IntPtr cursor, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingCursorReleaseFn(IntPtr cursor);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingTypeInfoFn(IntPtr recording, uint type, byte[] buffer, UIntPtr cap, out UIntPtr needed);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate Status RecordingDecodeFn(IntPtr recording, uint number, ref byte bytes, UIntPtr length, byte[] buffer,
                                               UIntPtr cap, out UIntPtr needed);
}
