from app.domain.catalog import Device, VARIANTS


class StaticDeviceRepository:
    def list_devices(self) -> list[Device]:
        return [Device(v['id'], v['manufacturer'], v['model']+' '+v['variant'],
                       v['platform'], v['radio'], v.get('status', 'unverified')) for v in VARIANTS.values()]
