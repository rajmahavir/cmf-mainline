/* Link-time stub only, so libfpclient.so gets DT_NEEDED libbinder_ndk.so; the real library is loaded at run time. */
#define S(n) void n(void) {}
S(AIBinder_Class_define) S(AIBinder_new) S(AIBinder_markVintfStability) S(AServiceManager_getService)
S(AIBinder_associateClass) S(AIBinder_prepareTransaction) S(AIBinder_transact) S(AParcel_writeInt32)
S(AParcel_writeFloat) S(AParcel_writeStrongBinder) S(AParcel_readStrongBinder) S(AParcel_readByte)
S(AParcel_readInt32) S(AParcel_readStatusHeader) S(AParcel_writeStatusHeader) S(AParcel_writeString)
S(AStatus_isOk) S(AStatus_getExceptionCode) S(AStatus_getServiceSpecificError) S(AStatus_newOk)
S(AStatus_delete) S(AParcel_delete) S(ABinderProcess_setThreadPoolMaxThreadCount) S(ABinderProcess_startThreadPool) S(AParcel_getDataSize) S(AParcel_marshal) S(AParcel_writeInt64) S(AParcel_readInt64) S(AParcel_writeByteArray) S(AParcel_getDataPosition) S(AParcel_setDataPosition) S(AParcel_appendFrom) S(AServiceManager_addService) S(ABinderProcess_joinThreadPool)
