package com.girassol.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class CitizenAccessibilityTest {
    @Test fun cidadaoMudoNuncaUsaCanalDeAudio() {
        val mode = citizenCommunicationUi(speakerMute = true, listenerDeaf = false)
        assertEquals(CitizenCommunicationUi.SIGN_AND_WRITING, mode)
        assertTrue(citizenCommunicationLabel(mode).contains("sem áudio"))
    }

    @Test fun cidadaoSurdoRecebeMensagemVisualMesmoComFalanteOuvinte() {
        val mode = citizenCommunicationUi(speakerMute = false, listenerDeaf = true)
        assertEquals(CitizenCommunicationUi.VISUAL_ONLY, mode)
        assertTrue(citizenCommunicationLabel(mode).contains("visual"))
    }

    @Test fun mudezTemPrioridadeEContinuaSemEmissaoVocal() {
        assertEquals(
            CitizenCommunicationUi.SIGN_AND_WRITING,
            citizenCommunicationUi(speakerMute = true, listenerDeaf = true)
        )
    }

    @Test fun falaConvencionalMantemLegendaDisponivel() {
        val mode = citizenCommunicationUi(speakerMute = false, listenerDeaf = false)
        assertEquals(CitizenCommunicationUi.AUDIO_WITH_CAPTIONS, mode)
        assertTrue(citizenCommunicationLabel(mode).contains("legenda"))
    }
}
