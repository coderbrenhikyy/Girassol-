import unittest
import numpy as np
from aether_ai.lora_dora import AdapterConfig, CognitiveAdapterTrainer, LinearAdapterNumpy


class TestLoRADoRA(unittest.TestCase):
    def test_dora_initial_identity_and_loss_decrease(self):
        rng = np.random.default_rng(7)
        W0 = rng.normal(0.0, 0.5, size=(6, 16))
        layer = LinearAdapterNumpy(W0, rank=4, alpha=8.0, mode="DoRA", seed=7)

        # No passo 0 (B = 0, m = ||W0||_c), W_eff deve igualar W0 exatamente
        W_eff, _, _ = layer.effective_weight()
        np.testing.assert_allclose(W_eff, W0, atol=1e-6)

        trainer = CognitiveAdapterTrainer(seed=7)
        report = trainer.train(AdapterConfig(mode="DoRA", rank=4, alpha=8.0, epochs=12, learning_rate=0.02))
        self.assertLess(report.final_loss, report.initial_loss)
        self.assertGreater(report.magnitude_drift, 0.0)
        self.assertGreater(report.precision_boost, 0.0)

    def test_lora_vs_dora_modes(self):
        trainer = CognitiveAdapterTrainer(seed=11)
        rep_lora = trainer.train(AdapterConfig(mode="LoRA", rank=4, epochs=10))
        rep_dora = trainer.train(AdapterConfig(mode="DoRA", rank=4, epochs=10))
        self.assertEqual(rep_lora.magnitude_drift, 0.0)
        self.assertGreater(rep_dora.magnitude_drift, 0.0)

    def test_precision_boost_sem_bonus_por_modo(self):
        # Garante que o indicador depende so da perda medida, identicamente para LoRA e DoRA
        for mode in ("LoRA", "DoRA"):
            trainer = CognitiveAdapterTrainer(seed=5)
            rep = trainer.train(AdapterConfig(mode=mode, rank=4, epochs=8))
            gain = max(0.0, rep.initial_loss - rep.final_loss)
            expected = round(min(1.4, 0.35 + 1.8 * gain), 4)
            self.assertAlmostEqual(rep.precision_boost, expected, places=4)


if __name__ == "__main__":
    unittest.main()
