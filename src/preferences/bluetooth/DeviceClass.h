#ifndef DEVICE_CLASS_H
#define DEVICE_CLASS_H


#include <SupportDefs.h>
#include <String.h>


class BView;
class BPoint;


class DeviceClass {
public:
	static constexpr float	PixelsForIcon = 32.0f;

								DeviceClass(uint32 value = 0);

			uint32				Value() const { return fValue; }
			uint8				MajorDeviceClass() const
									{ return (fValue >> 8) & 0x1f; }
			uint8				MinorDeviceClass() const
									{ return (fValue >> 2) & 0x3f; }
			uint16				ServiceClass() const
									{ return (fValue >> 13) & 0x7ff; }
			bool				IsUnknownDeviceClass() const
									{ return fValue == 0; }

			void				GetMajorDeviceClass(BString& text) const;
			void				GetMinorDeviceClass(BString& text) const;
			void				GetServiceClass(BString& text) const;
			void				Draw(BView* owner, BPoint where) const;

private:
			uint32				fValue;
};


#endif	// DEVICE_CLASS_H
