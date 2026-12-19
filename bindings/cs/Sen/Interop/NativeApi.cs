// === NativeApi.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;
using System.Threading;

namespace Sen.Interop
{
    /// <summary>
    /// The C library, bound: loaded once for the process, every entry resolved, the ABI declared and every layout
    /// checked. It stays loaded until the process ends, so a callback, a timer or a log line can reach it at any time.
    /// </summary>
    internal sealed class NativeApi
    {
        private static readonly object lock_ = new object();
        private static NativeApi? current_;

        internal readonly AbiVersionFn AbiVersion;
        internal readonly AbiDeclareFn AbiDeclare;
        internal readonly LastErrorFn LastErrorText;
        internal readonly SetLastErrorFn SetLastError;
        internal readonly AbiLayoutFn AbiLayout;
        internal readonly LogFn Log;
        internal readonly LogEnabledFn LogEnabled;
        internal readonly ConfigTakeFromYamlFileFn ConfigTakeFromYamlFile;
        internal readonly ConfigTakeFromYamlStringFn ConfigTakeFromYamlString;
        internal readonly ConfigAddComponentFn ConfigAddComponent;
        internal readonly ConfigReleaseFn ConfigRelease;
        internal readonly KernelTakeNewFn KernelTakeNew;
        internal readonly KernelStartFn KernelStart;
        internal readonly KernelRequestStopFn KernelRequestStop;
        internal readonly KernelJoinFn KernelJoin;
        internal readonly KernelReleaseFn KernelRelease;
        internal readonly ComponentReportFailureFn ComponentReportFailure;
        internal readonly ComponentReleaseFn ComponentRelease;
        internal readonly CountsReadFn CountsRead;
        internal readonly ComponentHostFn ComponentHost;
        internal readonly OwnedHostFn OwnedHost;
        internal readonly HostReleaseFn HostRelease;
        internal readonly HostRequestStopFn HostRequestStop;
        internal readonly HostTimeFn HostTime;
        internal readonly HostStartTimeFn HostStartTime;
        internal readonly HostTargetCycleFn HostTargetCycle;
        internal readonly HostStopRequestedFn HostStopRequested;
        internal readonly HostIsVirtualTimeFn HostIsVirtualTime;
        internal readonly HostSessionsFn HostSessions;
        internal readonly HostConfiguredBusesFn HostConfiguredBuses;
        internal readonly HostAppNameFn HostAppName;
        internal readonly HostConfigFilePathFn HostConfigFilePath;
        internal readonly HostImportedPackagesFn HostImportedPackages;
        internal readonly HostLoadedComponentsFn HostLoadedComponents;
        internal readonly HostTransportVersionFn HostTransportVersion;
        internal readonly ObjectIdOfFn ObjectIdOf;
        internal readonly ObjectNameFn ObjectName;
        internal readonly ObjectLastCommitFn ObjectLastCommit;
        internal readonly ObjectCallFn ObjectCall;
        internal readonly ObjectRequestFn ObjectRequest;
        internal readonly CallWithholdCompletionFn CallWithholdCompletion;
        internal readonly CallReleaseFn CallRelease;
        internal readonly ObjectOnEventFn ObjectOnEvent;
        internal readonly ObjectOnChangedFn ObjectOnChanged;
        internal readonly RegistrationReleaseFn RegistrationRelease;
        internal readonly MemberIdFn MemberId;
        internal readonly HostSourceTakeFn HostSourceTake;
        internal readonly SourceReleaseFn SourceRelease;
        internal readonly OwnedTakeNewFn OwnedTakeNew;
        internal readonly OwnedStageFn OwnedStage;
        internal readonly OwnedRaiseFn OwnedRaise;
        internal readonly OwnedReadFn OwnedStaged;
        internal readonly OwnedReadFn OwnedCurrent;
        internal readonly OwnedReleaseFn OwnedRelease;
        internal readonly ExportClassFn ExportClass;
        internal readonly OwnedTakeExportedFn OwnedTakeExported;
        internal readonly OwnedFailHookFn OwnedFailHook;
        internal readonly SourceAddFn SourceAdd;
        internal readonly SourceRemoveFn SourceRemove;
        internal readonly SinkWriteFn SinkWrite;
        internal readonly DeferredCompleteFn DeferredComplete;
        internal readonly DeferredFailFn DeferredFail;
        internal readonly SubscriptionTakeNewFn SubscriptionTakeNew;
        internal readonly SubscriptionStoreFn SubscriptionStore;
        internal readonly SubscriptionObjectBorrowByNameFn SubscriptionObjectBorrowByName;
        internal readonly SubscriptionObjectAtFn SubscriptionObjectAt;
        internal readonly SubscriptionReleaseFn SubscriptionRelease;
        internal readonly DrDefaultsFn DrDefaults;
        internal readonly DrExtrapolateFn DrExtrapolate;
        internal readonly DrSmoothFn DrSmooth;
        internal readonly DrExceedsFn DrExceeds;
        internal readonly DrClassifyFn DrClassify;
        internal readonly DrToGeodeticFn DrToGeodetic;
        internal readonly DrFromGeodeticFn DrFromGeodetic;
        internal readonly RecordingOpenFn RecordingOpen;
        internal readonly RecordingReleaseFn RecordingRelease;
        internal readonly RecordingSummaryGetFn RecordingSummaryGet;
        internal readonly RecordingReadFn RecordingTypeNames;
        internal readonly RecordingTypeDescribeFn RecordingTypeDescribe;
        internal readonly RecordingReadFn RecordingObjects;
        internal readonly RecordingReadFn RecordingKeyframes;
        internal readonly RecordingKeyframeNearestFn RecordingKeyframeNearest;
        internal readonly RecordingCursorMakeFn RecordingCursorBegin;
        internal readonly RecordingCursorKeyframeFn RecordingCursorKeyframe;
        internal readonly RecordingCursorObjectFn RecordingCursorObject;
        internal readonly RecordingCursorMakeFn RecordingCursorAnnotations;
        internal readonly RecordingCursorAdvanceFn RecordingCursorAdvance;
        internal readonly RecordingCursorDetailFn RecordingCursorDetail;
        internal readonly RecordingCursorReleaseFn RecordingCursorRelease;
        internal readonly RecordingTypeInfoFn RecordingTypeInfo;
        internal readonly RecordingDecodeFn RecordingValue;
        internal readonly RecordingDecodeFn RecordingEventArgs;

        private NativeApi(Library library)
        {
            Library = library;
            AbiVersion = Bind<AbiVersionFn>("sen_abi_version");
            AbiDeclare = Bind<AbiDeclareFn>("sen_abi_declare");
            LastErrorText = Bind<LastErrorFn>("sen_last_error");
            SetLastError = Bind<SetLastErrorFn>("sen_set_last_error");
            AbiLayout = Bind<AbiLayoutFn>("sen_abi_layout");
            Log = Bind<LogFn>("sen_log");
            LogEnabled = Bind<LogEnabledFn>("sen_log_enabled");
            // The version is read before the other entries are bound, so a library of another ABI is refused
            // by its version and not by whichever of its exports happens to be missing.
            uint theirs = AbiVersion();
            if (theirs != Abi.Version)
            {
                throw new SenException(SenErrorKind.Internal,
                                       "the native library is ABI version " + theirs + " and this runtime was built for " + Abi.Version);
            }
            ConfigTakeFromYamlFile = Bind<ConfigTakeFromYamlFileFn>("sen_config_take_from_yaml_file");
            ConfigTakeFromYamlString = Bind<ConfigTakeFromYamlStringFn>("sen_config_take_from_yaml_string");
            ConfigAddComponent = Bind<ConfigAddComponentFn>("sen_config_add_component");
            ConfigRelease = Bind<ConfigReleaseFn>("sen_config_release");
            KernelTakeNew = Bind<KernelTakeNewFn>("sen_kernel_take_new");
            KernelStart = Bind<KernelStartFn>("sen_kernel_start");
            KernelRequestStop = Bind<KernelRequestStopFn>("sen_kernel_request_stop");
            KernelJoin = Bind<KernelJoinFn>("sen_kernel_join");
            KernelRelease = Bind<KernelReleaseFn>("sen_kernel_release");
            ComponentReportFailure = Bind<ComponentReportFailureFn>("sen_component_report_failure");
            ComponentRelease = Bind<ComponentReleaseFn>("sen_component_release");
            CountsRead = Bind<CountsReadFn>("sen_counts_read");
            ComponentHost = Bind<ComponentHostFn>("sen_component_host");
            OwnedHost = Bind<OwnedHostFn>("sen_owned_host");
            HostRelease = Bind<HostReleaseFn>("sen_host_release");
            HostRequestStop = Bind<HostRequestStopFn>("sen_host_request_stop");
            HostTime = Bind<HostTimeFn>("sen_host_time");
            HostStartTime = Bind<HostStartTimeFn>("sen_host_start_time");
            HostTargetCycle = Bind<HostTargetCycleFn>("sen_host_target_cycle");
            HostStopRequested = Bind<HostStopRequestedFn>("sen_host_stop_requested");
            HostIsVirtualTime = Bind<HostIsVirtualTimeFn>("sen_host_is_virtual_time");
            HostSessions = Bind<HostSessionsFn>("sen_host_sessions");
            HostConfiguredBuses = Bind<HostConfiguredBusesFn>("sen_host_configured_buses");
            HostAppName = Bind<HostAppNameFn>("sen_host_app_name");
            HostConfigFilePath = Bind<HostConfigFilePathFn>("sen_host_config_file_path");
            HostImportedPackages = Bind<HostImportedPackagesFn>("sen_host_imported_packages");
            HostLoadedComponents = Bind<HostLoadedComponentsFn>("sen_host_loaded_components");
            HostTransportVersion = Bind<HostTransportVersionFn>("sen_host_transport_version");
            ObjectIdOf = Bind<ObjectIdOfFn>("sen_object_id_of");
            ObjectName = Bind<ObjectNameFn>("sen_object_name");
            ObjectLastCommit = Bind<ObjectLastCommitFn>("sen_object_last_commit");
            ObjectCall = Bind<ObjectCallFn>("sen_object_call");
            ObjectRequest = Bind<ObjectRequestFn>("sen_object_request");
            CallWithholdCompletion = Bind<CallWithholdCompletionFn>("sen_call_withhold_completion");
            CallRelease = Bind<CallReleaseFn>("sen_call_release");
            ObjectOnEvent = Bind<ObjectOnEventFn>("sen_object_on_event");
            ObjectOnChanged = Bind<ObjectOnChangedFn>("sen_object_on_changed");
            RegistrationRelease = Bind<RegistrationReleaseFn>("sen_registration_release");
            MemberId = Bind<MemberIdFn>("sen_member_id");
            HostSourceTake = Bind<HostSourceTakeFn>("sen_host_source_take");
            SourceRelease = Bind<SourceReleaseFn>("sen_source_release");
            OwnedTakeNew = Bind<OwnedTakeNewFn>("sen_host_owned_take_new");
            OwnedStage = Bind<OwnedStageFn>("sen_owned_stage");
            OwnedRaise = Bind<OwnedRaiseFn>("sen_owned_raise");
            OwnedStaged = Bind<OwnedReadFn>("sen_owned_staged");
            OwnedCurrent = Bind<OwnedReadFn>("sen_owned_current");
            OwnedRelease = Bind<OwnedReleaseFn>("sen_owned_release");
            ExportClass = Bind<ExportClassFn>("sen_export_class");
            OwnedTakeExported = Bind<OwnedTakeExportedFn>("sen_owned_take_exported");
            OwnedFailHook = Bind<OwnedFailHookFn>("sen_owned_fail_hook");
            SourceAdd = Bind<SourceAddFn>("sen_source_add");
            SourceRemove = Bind<SourceRemoveFn>("sen_source_remove");
            SinkWrite = Bind<SinkWriteFn>("sen_sink_write");
            DeferredComplete = Bind<DeferredCompleteFn>("sen_deferred_complete");
            DeferredFail = Bind<DeferredFailFn>("sen_deferred_fail");
            SubscriptionTakeNew = Bind<SubscriptionTakeNewFn>("sen_host_subscription_take_new");
            SubscriptionStore = Bind<SubscriptionStoreFn>("sen_subscription_store");
            SubscriptionObjectBorrowByName = Bind<SubscriptionObjectBorrowByNameFn>("sen_subscription_object_borrow_by_name");
            SubscriptionObjectAt = Bind<SubscriptionObjectAtFn>("sen_subscription_object_at");
            SubscriptionRelease = Bind<SubscriptionReleaseFn>("sen_subscription_release");
            DrDefaults = Bind<DrDefaultsFn>("sen_dr_defaults");
            DrExtrapolate = Bind<DrExtrapolateFn>("sen_dr_extrapolate");
            DrSmooth = Bind<DrSmoothFn>("sen_dr_smooth");
            DrExceeds = Bind<DrExceedsFn>("sen_dr_exceeds");
            DrClassify = Bind<DrClassifyFn>("sen_dr_classify");
            DrToGeodetic = Bind<DrToGeodeticFn>("sen_dr_to_geodetic");
            DrFromGeodetic = Bind<DrFromGeodeticFn>("sen_dr_from_geodetic");
            RecordingOpen = Bind<RecordingOpenFn>("sen_recording_open");
            RecordingRelease = Bind<RecordingReleaseFn>("sen_recording_release");
            RecordingSummaryGet = Bind<RecordingSummaryGetFn>("sen_recording_summary_get");
            RecordingTypeNames = Bind<RecordingReadFn>("sen_recording_type_names");
            RecordingTypeDescribe = Bind<RecordingTypeDescribeFn>("sen_recording_type_describe");
            RecordingObjects = Bind<RecordingReadFn>("sen_recording_objects");
            RecordingKeyframes = Bind<RecordingReadFn>("sen_recording_keyframes");
            RecordingKeyframeNearest = Bind<RecordingKeyframeNearestFn>("sen_recording_keyframe_nearest");
            RecordingCursorBegin = Bind<RecordingCursorMakeFn>("sen_recording_cursor_begin");
            RecordingCursorKeyframe = Bind<RecordingCursorKeyframeFn>("sen_recording_cursor_keyframe");
            RecordingCursorObject = Bind<RecordingCursorObjectFn>("sen_recording_cursor_object");
            RecordingCursorAnnotations = Bind<RecordingCursorMakeFn>("sen_recording_cursor_annotations");
            RecordingCursorAdvance = Bind<RecordingCursorAdvanceFn>("sen_recording_cursor_advance");
            RecordingCursorDetail = Bind<RecordingCursorDetailFn>("sen_recording_cursor_detail");
            RecordingCursorRelease = Bind<RecordingCursorReleaseFn>("sen_recording_cursor_release");
            RecordingTypeInfo = Bind<RecordingTypeInfoFn>("sen_recording_type_info");
            RecordingValue = Bind<RecordingDecodeFn>("sen_recording_value");
            RecordingEventArgs = Bind<RecordingDecodeFn>("sen_recording_event_args");
        }

        internal Library Library { get; }

        /// <summary>
        /// The C library, loaded, bound and checked on first use and kept for the process. A first use that fails keeps
        /// nothing of the binding, so the next use tries again.
        /// </summary>
        internal static NativeApi Get()
        {
            NativeApi? api = Volatile.Read(ref current_);
            if (api != null)
            {
                return api;
            }
            lock (lock_)
            {
                api = current_;
                if (api == null)
                {
                    api = new NativeApi(Library.Load(Library.Locate()));
                    api.Declare();
                    Volatile.Write(ref current_, api);
                }
                return api;
            }
        }

        /// <summary>The message of the last failing call on this thread, read before control returns to an author.</summary>
        internal string LastError()
        {
            return Memory.Utf8FromNulTerminated(LastErrorText());
        }

        /// <summary>For tests only, and the test harness: what the C library holds for the whole process, from any thread.</summary>
        internal Counts ReadCounts()
        {
            Counts counts = default;
            counts.Size = (uint)Marshal.SizeOf(typeof(Counts));
            Errors.Check(this, CountsRead(ref counts), "reading the library's counts");
            return counts;
        }

        /// <summary>
        /// The size and field offsets the library was compiled with for one struct kind. Every refusal here is a
        /// mismatch between this runtime and the library, so each is Internal.
        /// </summary>
        internal uint[] ReadLayout(AbiStruct kind)
        {
            uint[] values = new uint[16];
            while (true)
            {
                UIntPtr needed;
                Status status = AbiLayout((int)kind, values, (UIntPtr)values.Length, out needed);
                if (status == Status.Ok)
                {
                    Array.Resize(ref values, (int)(ulong)needed);
                    return values;
                }
                // A library that refuses a buffer and asks for no more than it had would be asked for ever.
                if (status != Status.BufferTooSmall || (ulong)needed <= (ulong)values.Length)
                {
                    throw Errors.For(Status.Internal, "reading the library's layout of " + kind + ": " + LastError());
                }
                values = new uint[(int)(ulong)needed];
            }
        }

        private void Declare()
        {
            // The versions differ, or the platform's pointers are not 64 bits: a library this runtime cannot use.
            Status status = AbiDeclare(Abi.Version);
            if (status != Status.Ok)
            {
                throw Errors.For(Status.Internal, "declaring this runtime's ABI version: " + LastError());
            }
            foreach (Layouts.Mirror mirror in Layouts.All)
            {
                string? disagreement = Layouts.Compare(mirror, ReadLayout(mirror.Kind));
                if (disagreement != null)
                {
                    throw new SenException(SenErrorKind.Internal,
                                           "this runtime's layout of " + disagreement + "; it was not built for this library");
                }
            }
        }

        private T Bind<T>(string entry)
            where T : Delegate
        {
            return Marshal.GetDelegateForFunctionPointer<T>(Library.Export(entry));
        }
    }
}
