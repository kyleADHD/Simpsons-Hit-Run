//===========================================================================
// Copyright (C) 2003 Radical Entertainment Ltd.  All rights reserved.
//
// Component:   CGuiScreenDisplay
//
// Description: 
//              
//
// Authors:     Tony Chu
//
// Revisions		Date			Author	    Revision
//                  2003/06/16      TChu        Created for SRR2
//
//===========================================================================

#ifndef GUISCREENDISPLAY_H
#define GUISCREENDISPLAY_H

//===========================================================================
// Nested Includes
//===========================================================================
#include <presentation/gui/guiscreen.h>
#include <strings/unicodeString.h>
#include <pddi/gl/glshader.hpp>

//===========================================================================
// Forward References
//===========================================================================
class CGuiMenu;
namespace Scrooby { class Text; }

//===========================================================================
// Interface Definitions
//===========================================================================
class CGuiScreenDisplay : public CGuiScreen
{
public:
    CGuiScreenDisplay( Scrooby::Screen* pScreen, CGuiEntity* pParent );
    virtual ~CGuiScreenDisplay();

	virtual void HandleMessage( eGuiMessage message, 
			                    unsigned int param1 = 0,
								unsigned int param2 = 0 );

    virtual CGuiMenu* HasMenu() { return m_pMenu; }

protected:
    void InitIntro();
	void InitRunning();
	void InitOutro();

private:
    void ApplySettings();
    void RefreshDisplaySelections();
    void FinishPreview( bool keep );
    void UpdatePreviewLabel();
    int CurrentGraphicsPreset() const;
    void ApplyGraphicsPreset( int preset );
    void SaveGraphicsSettings();

private:
    enum eMenuItem
    {
        MENU_ITEM_RESOLUTION,
        MENU_ITEM_GRAPHICS,   // was colour depth; the menu data still names it ColourDepth
        MENU_ITEM_DISPLAY_MODE,
        MENU_ITEM_GAMMA,
        MENU_ITEM_APPLY_CHANGES,

        NUM_MENU_ITEMS
    };

    CGuiMenu* m_pMenu;
    bool m_changedGamma;
    Scrooby::Text* m_applyText = nullptr;
    UnicodeString m_applyLabel;
    unsigned int m_previewDeadline = 0;
    unsigned int m_previewSeconds = 0;
    bool m_previewActive = false;
    int m_previousResolution = 0;
    int m_previousBpp = 32;
    int m_previousMode = 0;
    bool m_changedGraphics = false;
    // Renderer options as they were when the screen opened, for "Custom".
    pglGraphicsSettings m_customGraphics;
};

#endif // GUISCREENDISPLAY_H
