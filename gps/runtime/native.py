import dbus,time,socket,json
bus=dbus.SystemBus()
service='org.freedesktop.GeoClue2'
obj=lambda path:bus.get_object(service,path)
manager=dbus.Interface(obj('/org/freedesktop/GeoClue2/Manager'),service+'.Manager')
client=obj(manager.GetClient())
p=dbus.Interface(client,'org.freedesktop.DBus.Properties')
i=service+'.Client'
p.Set(i,'DesktopId',dbus.String('cmf-gps-check'))
p.Set(i,'RequestedAccuracyLevel',dbus.UInt32(8))
dbus.Interface(client,i).Start()
print('Client active',p.Get(i,'Active'),flush=True)
last=None
for tick in range(180):
    path=p.Get(i,'Location')
    if path!='/' and path!=last:
        last=path
        loc=dbus.Interface(obj(path),'org.freedesktop.DBus.Properties').GetAll(service+'.Location')
        print('GeoClue report, matches test',abs(loc['Latitude']-1)<0.0001 and abs(loc['Longitude']+2)<0.0001,'accuracy',float(loc['Accuracy']),'age',round(time.time()-loc['Timestamp'][0],1),flush=True)
    time.sleep(2)
dbus.Interface(client,i).Stop()
