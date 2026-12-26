#ifndef PAIRING_AGENT_H_
#define PAIRING_AGENT_H_


#include <Messenger.h>
#include <String.h>
#include <SupportDefs.h>


class PairingAgent {
public:
	struct Private;

								PairingAgent();
								~PairingAgent();

	// Called by the UI thread.
			void				SetPromptTarget(const BMessenger& target);
			status_t			Start(BString& error);
			bool				IsRunning() const;
			void				Respond(int32 requestId, bool accepted,
									const char* value = NULL);
			void				Stop();

private:
			Private*			fPrivate;

								PairingAgent(const PairingAgent&);
			PairingAgent&		operator=(const PairingAgent&);
};


#endif	// PAIRING_AGENT_H_
