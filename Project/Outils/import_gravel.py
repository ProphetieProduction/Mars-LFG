import os
os.environ['MJ_WHAT']='audio'
os.environ['MJ_ONLY']='A_Gravel_Loop,A_Gravel_Loop_2,A_Gravel_Loop_3'
exec(open(r'C:\MarsLFG\Project\Outils\import_assets.py',encoding='utf-8').read(), {'__name__':'__main__','__file__':r'C:\MarsLFG\Project\Outils\import_assets.py'})
